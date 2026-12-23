from lab import *
import hashlib, random, traceback, threading
T0=time.time()
def step(name):
    def deco(f):
        t=time.time(); print(f"\n===== {name}  (at {t-T0:.0f}s)", flush=True)
        try: f()
        except Exception: traceback.print_exc()
        print(f"===== end {name}: {time.time()-t:.1f}s", flush=True)
    return deco
def tcli(*a, **k):
    t=time.time(); k.setdefault("quiet",True); r=cli(*a,**k); out=r[1]
    lines=out.splitlines(); 
    print(f"$ {' '.join(map(str,a))}  [exit {r[0]}, {time.time()-t:.1f}s, {len(lines)} lines]")
    print("\n".join(l[-400:] for l in (lines if len(lines)<=26 else lines[:12]+["   ..."]+lines[-13:])),"\n",flush=True); return r
W=Path("C:/w"); W.mkdir(); DB=W/"db"/"big.brodalf"; DB.parent.mkdir()
os.environ["BRODALF_LOG"]=str(OUT/"app.log")
roots=[]
@step("make files")
def _():
    # root 1: 100,000 in one folder
    r=W/"Flat"; (r/"one").mkdir(parents=True); roots.append(r)
    for i in range(100000):
        with open(r/"one"/f"f{i:06}.txt","wb") as f: f.write(b"flat %d"%i)
    print("flat",time.time()-T0)
    r=W/"Tree"; roots.append(r)
    for d in range(1500):
        p=r/f"y{d%15}"/f"m{d}"; p.mkdir(parents=True)
        for i in range(100):
            with open(p/f"doc {i}.txt","wb") as f: f.write(b"tree %d %d"%(d,i))
    print("tree",time.time()-T0)
    p=r
    for k in range(20):
        p=p/f"level-{k:02}-with-a-longer-name"; os.makedirs("\\\\?\\"+str(p),exist_ok=True)
        for i in range(5):
            with open("\\\\?\\"+str(p/f"deep{i}.txt"),"wb") as f: f.write(b"deep %d %d"%(k,i))
    for n in range(28):
        r=W/f"Root {n:02}"; r.mkdir(); roots.append(r)
        for i in range(100): (r/f"r{i}.txt").write_text(f"root {n} {i}")
    v=W/"Root 00"/"versions.txt"; v.write_text("version 0")
@step("new+scan")
def _():
    tcli("new",DB,*roots); tcli("scan",DB,timeout=1200); tcli("scan",DB,timeout=1200)
D=[]
@step("drives")
def _():
    for i in range(12):
        d=Drive(f"D{i}",mb=6000 if i<2 else 1500); D.append(d)
        tcli("drive",DB,d.root,f"Drive {i}")
        if i>1: pass
@step("backup to drive 0")
def _(): tcli("backup",DB,D[0].root,timeout=1500)
@step("views")
def _():
    for a in (["status",DB],["drives",DB],["need",DB],["at-risk",DB],["sets",DB],["roots",DB],["preview",DB,D[1].root],["pending",DB],["search",DB,"f0999"],["restore-plan",DB],["largest",DB],["changed",DB]): tcli(*a)
    tcli("versions",DB,"Flat","one/f000001.txt"); tcli("export",DB,OUT/"x.csv"); print("csv",(OUT/"x.csv").stat().st_size); (OUT/"x.csv").unlink()
    print("db size",DB.stat().st_size)
@step("window on it")
def _():
    t=time.time(); a=App(DB,wait=4); a.shot("big-1-open")
    a.win.move_window(0,0,1600,1000)
    for i in range(12):
        time.sleep(3); a.shot(f"big-2-{i}") if i in (0,3,11) else None
    print(a.texts()[:6000])
    global A; A=a
    from pywinauto import mouse
    def resp():
        t=time.time(); ctypes.windll.user32.SendMessageTimeoutW(a.win.handle,0,0,0,2,60000,ctypes.byref(ctypes.c_ulong())); return time.time()-t
    for k in ("^1","^2","^3","^4","^5","^6"):
        a.win.set_focus(); t=time.time(); a.keys(k); x=resp(); print("tab",k,"answered after %.2f"%(time.time()-t)); time.sleep(1.5); a.shot("big-tab-"+k[1])
    a.keys("^1")
    trees=[c for c in a.win.descendants() if "TreeView" in c.class_name()]
    print(trees)
    tv=trees[0]; tv.set_focus()
    print([r.text() for r in tv.roots()][:40])
    root=[r for r in tv.roots() if "Flat" in r.text()][0]
    t=time.time(); root.select(); resp(); print("select Flat %.2f"%(time.time()-t))
    t=time.time(); root.expand(); resp(); time.sleep(.5); ch=root.children(); print([c.text() for c in ch])
    t=time.time(); ch[0].select(); r=resp(); print("select 100k folder: %.2f"%(time.time()-t)); time.sleep(3); a.shot("big-flat")
    lv=[c for c in a.win.descendants() if "SysListView32" in c.class_name() and c.is_visible()]
    for l in lv: print(l.class_name(), l.item_count())
    lv[0].set_focus(); t=time.time(); a.keys("{END}"); resp(); print("END %.2f"%(time.time()-t)); a.shot("big-flat-end")
    t=time.time(); a.keys("^a"); resp(); print("ctrl-a %.2f"%(time.time()-t)); time.sleep(1); a.shot("big-flat-all")
    a.close()
print("total",time.time()-T0)
@step("200 versions")
def _():
    v=W/"Root 00"/"versions.txt"
    db2=W/"db"/"ver.brodalf"; tcli("new",db2,W/"Root 00"); tcli("drive",db2,D[2].root,"V drive")
    t=time.time()
    for i in range(200):
        v.write_text(f"version {i} "+"x"*i); cli("backup",db2,D[2].root,"--scan",quiet=True)
        if time.time()-t>240: print("stopped at",i); break
    print("200 versions took",time.time()-t)
    tcli("versions",db2,"Root 00","versions.txt"); tcli("old-versions",db2); tcli("check",db2,D[2].root)
    rec=W/"rec.brodalf"; tcli("recover",D[2].root,rec); tcli("restore",rec,W/"vr"); print((W/"vr"/"versions.txt").read_text()[:20])
    tcli("status",db2,"V drive")
@step("100 GB sparse")
def _():
    s=W/"Sparse"; s.mkdir(); f=s/"vm.vhd"; f.write_bytes(b""); print(ps(f"fsutil sparse setflag {f}; fsutil file seteof {f} {100*2**30}"))
    with open(f,"r+b") as h:
        for o in (0,50*2**30,100*2**30-4096): h.seek(o); h.write(b"DATA"*1024)
    db3=W/"db"/"sp.brodalf"; tcli("new",db3,s); tcli("scan",db3,timeout=900); tcli("drive",db3,D[3].root,"S drive"); tcli("preview",db3,D[3].root); tcli("backup",db3,D[3].root,timeout=900); print(ps(f"Get-PSDrive {D[3].letters[0]}")); 
    if time.time()-T0<1900: tcli("check",db3,D[3].root,timeout=600)
@step("check + restore of 270k")
def _():
    if time.time()-T0<1500:
        tcli("check",DB,D[0].root,timeout=700)
    if time.time()-T0<1800:
        tcli("restore",DB,W/"back",timeout=700)
        n=0;bad=0
        for r,ds,fs in os.walk("\\\\?\\"+str(W/"back")):
            n+=len(fs)
        print("restored files",n)
