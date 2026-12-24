from lab import *
import hashlib, mmap, os, random, shutil, threading, traceback, time
W=Path("C:/w"); W.mkdir(exist_ok=True)
def sha(p): 
    h=hashlib.sha256()
    with open(p,"rb") as f:
        for b in iter(lambda:f.read(1<<20),b""): h.update(b)
    return h.hexdigest()
def on_drive(d):
    s={}
    for r,_,fs in os.walk(d.root+"BRODALF"):
        for f in fs:
            p=os.path.join(r,f)
            try: s.setdefault(sha(p),[]).append(p)
            except Exception as e: print("unreadable",p,e)
    return s
def step(name):
    def deco(fn):
        print("\n########## "+name+"  t=%.0f"%(time.time()-T0),flush=True)
        try: fn()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return deco
T0=time.time()
def mm(p,off,data):
    f=open(p,"r+b"); m=mmap.mmap(f.fileno(),0); m[off:off+len(data)]=data; m.flush(); m.close(); f.close()
def keepdate(p,off,data):
    st=os.stat(p)
    with open(p,"r+b") as f: f.seek(off); f.write(data)
    os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
def fill(root,n=12):
    root=Path(root); root.mkdir(parents=True,exist_ok=True); rnd=random.Random(str(root))
    for i in range(n): (root/f"note{i:02}.txt").write_bytes(rnd.randbytes(3000+i))
    for n_ in ("map.dat","dates.xls","open.sqlite","away.dat","small.dat"): (root/n_).write_bytes(rnd.randbytes(300000))
    (root/"vault.hc").write_bytes(rnd.randbytes(20_000_000)); (root/"plain-container.tc").write_bytes(rnd.randbytes(3_000_000)); (root/"noext").write_bytes(rnd.randbytes(3_000_000))
def compare(src,d,db,label):
    s=on_drive(d); miss=[p.name for p in sorted(Path(src).rglob("*")) if p.is_file() and sha(p) not in s]
    print(f"== TRUTH {label}: not on {d.label} as now: {miss}")
    return miss
red=Drive("Red",mb=3000)
jn=Drive("SrcJ",mb=600); nj=Drive("SrcN",mb=600); ex=Drive("SrcX",fs="exfat",mb=600)
print(ps(f"fsutil usn createjournal m=33554432 a=4194304 {jn.letters[0]}:; fsutil usn queryjournal {jn.letters[0]}:; fsutil usn queryjournal {nj.letters[0]}:; fsutil usn queryjournal C:"))
srcs={"J":jn,"N":nj,"X":ex}
for k,d in srcs.items():
    fill(d.root+"data"); db=W/f"{k}.brodalf"
    cli("new",db,d.root+"data"); cli("drive",db,red.root,"Red"+k); 
    cli("target",db,1,quiet=True); cli("backup",db,red.root,"--scan"); compare(d.root+"data",red,db,k+" start")
def go(k,label,extra=()):
    db=W/f"{k}.brodalf"; cli("backup",db,red.root,"--scan"); m=compare(srcs[k].root+"data",red,db,k+" "+label); cli("need",db)
    if m: 
        print("-- bitrot scan"); cli("scan",db,"--bitrot"); cli("backup",db,red.root); compare(srcs[k].root+"data",red,db,k+" after bitrot "+label)
    return m
@step("a: mmap, date kept, containers")
def _():
    for k,d in srcs.items():
        r=Path(d.root+"data"); time.sleep(2.2)
        mm(r/"map.dat",1000,b"MAPPED"*10); keepdate(r/"dates.xls",500,b"KEPT"*10)
        keepdate(r/"vault.hc",5_000_000,b"VAULT"*10); keepdate(r/"plain-container.tc",1_000_000,b"TC"*10); mm(r/"noext",1_000_000,b"NOEXT"*10)
        go(k,"a")
@step("b: file held open and mapped over two scans, on J")
def _():
    r=Path(jn.root+"data"); f=open(r/"open.sqlite","r+b"); m=mmap.mmap(f.fileno(),0)
    db=W/"J.brodalf"
    for i in range(3):
        m[100*i:100*i+6]=b"OPEN%02d"%i; m.flush(); os.fsync(f.fileno()); time.sleep(2)
        cli("backup",db,red.root,"--scan"); print("-- i",i); compare(r,red,db,"open i=%d"%i); cli("need",db)
    m.close(); f.close(); time.sleep(1)
    cli("backup",db,red.root,"--scan"); compare(r,red,db,"after close"); 
@step("c: journal anew")
def _():
    r=Path(jn.root+"data"); L=jn.letters[0]
    mm(r/"small.dat",10,b"BEFORE-DELETE"); print(ps(f"fsutil usn deletejournal /d {L}:; fsutil usn createjournal m=1048576 a=262144 {L}:"))
    go("J","journal deleted and made anew")
@step("d: journal too small")
def _():
    r=Path(jn.root+"data"); db=W/"J.brodalf"; cli("backup",db,red.root,"--scan",quiet=True)
    mm(r/"small.dat",50,b"OVERFLOW")
    t=Path(jn.root+"other"); t.mkdir()
    for i in range(9000): 
        p=t/f"a-rather-long-file-name-to-fill-the-journal-{i}"; p.write_bytes(b"x"); p.unlink()
    print(ps(f"fsutil usn queryjournal {jn.letters[0]}:"))
    go("J","journal overflowed")
@step("e: unplugged in between")
def _():
    db=W/"J.brodalf"; cli("backup",db,red.root,"--scan",quiet=True); jn.unplug(); jn.plug()
    r=Path(jn.root+"data"); mm(r/"away.dat",50,b"AWAY"); jn.unplug(); jn.plug(); go("J","source unplugged between")
@step("f: change by map after the scan, backup without --scan")
def _():
    db=W/"J.brodalf"; r=Path(jn.root+"data"); (r/"new.dat").write_bytes(os.urandom(200000)); cli("scan",db); mm(r/"new.dat",50,b"AFTERSCAN"); cli("backup",db,red.root); compare(r,red,db,"f"); cli("need",db); go("J","f2")
# ---------- drives that go bad on Windows
src=Path("C:/pc/Documents"); src.mkdir(parents=True); rnd=random.Random(5)
for i in range(120):
    p=src/f"d{i%6}"/f"file{i:03}.bin"; p.parent.mkdir(exist_ok=True); p.write_bytes(rnd.randbytes(5_000_000 if i%4==0 else 20000+i))
B=W/"main.brodalf"; blue=Drive("Blue",mb=2500); green=Drive("Green",fs="exfat",mb=2500)
cli("new",B,src); cli("drive",B,blue.root,"Blue"); cli("drive",B,green.root,"Green"); cli("backup",B,"--plugged","--scan")
truth={str(p.relative_to(src)):sha(p) for p in src.rglob("*") if p.is_file()}
def checkdest(dst):
    dst=Path(dst); got={str(p.relative_to(dst)):sha(p) for p in dst.rglob("*") if p.is_file()}
    bad=[k for k in got if truth.get(k)!=got[k]]; miss=[k for k in truth if k not in got]; print(f"== RESTORED {dst}: {len(got)} files, wrong {bad[:8]}, missing {len(miss)} {miss[:5]}")
def corrupt(d,names,how):
    for r,_,fs in os.walk(d.root+"BRODALF"):
        for f in fs:
            if f in names:
                p=os.path.join(r,f)
                if how=="flip": keepdate(p,100,b"\x00BAD\x00")
                elif how=="del": os.unlink(p)
                elif how=="cut":
                    with open(p,"r+b") as h: h.truncate(77)
@step("g: damage on both drives, different files, then restore, check, backup, restore")
def _():
    corrupt(blue,{"file001.bin","file002.bin","file004.bin"},"flip"); corrupt(green,{"file005.bin","file006.bin"},"del"); corrupt(green,{"file009.bin"},"cut")
    corrupt(blue,{"file010.bin"},"flip"); corrupt(green,{"file010.bin"},"flip")
    cli("restore",B,"C:/r1"); checkdest("C:/r1"); cli("status",B); cli("need",B); cli("check",B,"Blue"); cli("check",B,"Green"); cli("need",B); cli("backup",B,"--plugged"); cli("check",B,"Blue"); cli("check",B,"Green"); cli("restore",B,"C:/r2"); checkdest("C:/r2")
@step("h: cable pulled during restore, then plugged in again")
def _():
    green.unplug()
    t=threading.Timer(0.9,lambda:(print("!! pull"),blue.unplug())); t.start(); cli("restore",B,"C:/r3"); t.join(); checkdest("C:/r3"); cli("status",B); cli("need",B)
    blue.plug(); cli("restore",B,"C:/r3"); checkdest("C:/r3"); cli("status",B)
@step("i: cable pulled during a check")
def _():
    green.plug(); green.unplug()
    t=threading.Timer(0.6,lambda:(print("!! pull"),blue.unplug())); t.start(); cli("check",B,"Blue"); t.join(); cli("status",B); cli("need",B); blue.plug(); cli("need",B); cli("check",B,"Blue"); cli("status",B)
@step("j: copies gone and back")
def _():
    base=next(Path(blue.root+"BRODALF").iterdir())
    base=[p for p in Path(blue.root+"BRODALF").iterdir() if p.is_dir()][0]; os.rename(base/"Documents",blue.root+"aside")
    cli("need",B); cli("check",B,"Blue"); cli("status",B); os.rename(blue.root+"aside",base/"Documents"); cli("status",B); cli("need",B); cli("restore",B,"C:/r4"); checkdest("C:/r4"); cli("need",B); cli("check",B,"Blue"); cli("need",B)
print("total",time.time()-T0)
