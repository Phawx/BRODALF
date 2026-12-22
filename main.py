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
def folder():
    G["red"]=Drive("Red","ntfs",1500); s=T/"Docs"; s.mkdir(); (s/"keep.txt").write_text("k"); (s/"Garden").write_text("plan one"); db=str(T/"g.brodalf"); cli("new",db,s); cli("drive",db,G["red"].root,"Red"); cli("backup",db,"Red","--scan"); time.sleep(1.5); (s/"Garden").write_text("plan two, longer"); cli("backup",db,"Red","--scan"); time.sleep(1.5); t=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(1.5)
    os.rename(s/"Garden",s/"x"); (s/"Garden").mkdir(); os.rename(s/"x",s/"Garden"/"Garden"); 
    for n in ("photo1.jpg","photo2.jpg","budget.xlsx"): (s/"Garden"/n).write_bytes(os.urandom(200000))
    cli("backup",db,"Red","--scan"); cli("status",db); cli("restore",db,T/"g1"); print("REAL",sorted(tree(s))); print("RESTORED",sorted(tree(T/"g1"))); cli("restore",db,T/"g2","--before",t); print(sorted(tree(T/"g2")))
    shutil.copy(db,T/"g_copy.brodalf"); a=App(db); time.sleep(3); a.shot("garden-after-open"); a.close()
def gui_only():
    db=str(T/"h.brodalf"); s=T/"Work"; s.mkdir(); (s/"keep.txt").write_text("k"); (s/"Garden").write_text("plan one"); cli("new",db,s); cli("drive",db,G["red"].root,"Red2"); cli("backup",db,"Red2","--scan"); time.sleep(1); (s/"old").mkdir(); os.rename(s/"Garden",s/"old"/"Garden"); (s/"Garden").mkdir()
    for n in ("photo1.jpg","photo2.jpg","budget.xlsx"): (s/"Garden"/n).write_bytes(os.urandom(200000))
    a=App(db); time.sleep(5); a.shot("work-after-scan"); a.close()
def rot_exfat():
    d=Drive("Card","exfat",400); p=Path(d.root)/"Photos"; p.mkdir(); db=str(T/"p.brodalf")
    for i in range(4): (p/f"p{i}.jpg").write_bytes(os.urandom(300000))
    cli("new",db,p); cli("option",db,"reserve_mb","8MB"); cli("drive",db,G["red"].root,"PRed"); cli("backup",db,"PRed","--scan"); G["red"].unplug(); G["red"].plug()
    flip(p/"p2.jpg"); cli("scan",db); cli("scan",db,"--bitrot"); shutil.move(p/"p2.jpg",T/"p2bad.jpg"); cli("restore",db,p,"--root","Photos","--path","p2.jpg"); cli("scan",db); cli("restore",db,p,"--root","Photos","--path","p2.jpg"); cli("scan",db); cli("scan",db,"--bitrot"); cli("scan",db)
    d.delete()
def small():
    s=T/"m"; s.mkdir(); db=str(T/"m.brodalf"); p=s/"touch.txt"; p.write_text("same"); os.utime(p,(1.7e9,1.7e9)); (s/"hid.txt").write_text("h"); subprocess.run(["attrib","+h","+r",str(s/"hid.txt")]); 
    subprocess.run(["fsutil","file","createnew",str(s/"vm.img"),"900000000"]); subprocess.run(["fsutil","sparse","setflag",str(s/"vm.img")]); subprocess.run(["fsutil","sparse","setrange",str(s/"vm.img"),"0","900000000"])
    cli("new",db,s); cli("option",db,"reserve_mb","64MB"); cli("drive",db,G["red"].root,"M"); cli("backup",db,"M","--scan"); time.sleep(1.5); t=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(1.5); os.utime(p,None); cli("scan",db); cli("restore",db,T/"mo","--before",t); print("time then 1.7e9; restored", os.stat(T/"mo"/"touch.txt").st_mtime); print(ps("attrib C:\\t\\mo\\*"))
    os.chdir(T); cli("restore",db,"rel","--path","vm.img"); cli("restore",db,T/"abs","--path","vm.img"); print(ps("fsutil sparse queryflag C:\\t\\rel\\vm.img; fsutil sparse queryflag C:\\t\\abs\\vm.img"))
    d=Drive("Tst","ntfs",600); cli("option",db,"reserve_mb","64MB"); cli("drive",db,d.root,"Tst"); cli("drive-test",db,"Tst","write","--yes"); cli("drive-test",db,"Tst","read"); d.delete()
def gonedrive():
    db=str(T/"g.brodalf"); cli("restore",db,"Q:\\there"); cli("restore-plan",db,"--dest","Q:\\there")
    d=Drive("Ful","ntfs",120); os.chdir(d.root); subprocess.run(["fsutil","file","createnew",d.root+"fill",str(shutil.disk_usage(d.root).free-400000)]); cli("restore",str(T/"h.brodalf"),"out"); cli("restore",str(T/"h.brodalf"),d.root+"out2"); os.chdir(T); d.delete()
def model():
    for seed in range(300,308):
        r=subprocess.run([sys.executable,str(HERE/"modelw.py"),str(seed),"25","C:/t/m%d"%seed,"30"],capture_output=True,timeout=300); print(r.stdout.decode("utf8","replace")[-3000:],r.stderr.decode("utf8","replace")[-1000:],flush=True)
        try: shutil.copy("C:/t/m%d/log"%seed, OUT/f"model{seed}.txt")
        except Exception as e: print(e)
os.environ["PYTHONIOENCODING"]="utf8"; sys.stdout.reconfigure(encoding="utf8",errors="replace")
for f in (folder,gui_only,rot_exfat,small,gonedrive,model): step(f)
