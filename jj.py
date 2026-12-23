from lab import *
import hashlib, traceback, random, shutil, time, os, sys
from pathlib import Path
import ctypes
A=None
N=[0]
random.seed(7)
def setapp(a):
    global A; A=a
def step(name):
    def d(f):
        print(f"\n######## {name}", flush=True)
        t=time.time()
        try: f()
        except Exception:
            traceback.print_exc(file=sys.stdout); 
            try: shot("ERR-"+name[:20].replace(" ","_"))
            except Exception: pass
        print(f"   ({time.time()-t:.1f}s)", flush=True)
        return f
    return d
def shot(n):
    N[0]+=1; A.shot(f"{N[0]:02d}-{n}")
def tops():
    return [w for w in A.app.windows() if w.is_visible()]
def dlg():
    d=[w for w in tops() if w.handle!=A.win.handle and w.class_name() not in ("tooltips_class32","#32768")]
    return d
def uiatext(w):
    r=[]
    try:
        u=A.uia(w)
        for e in u.descendants():
            t=e.window_text(); c=e.friendly_class_name()
            if t and c not in ("TitleBar",): 
                try: en="" if e.is_enabled() else " (grey)"
                except Exception: en=""
                r.append(f"    {c}: {t!r}{en}")
    except Exception as ex: r.append("uia err "+repr(ex))
    return "\n".join(r)
def dd():
    "print dialogs"
    ds=dlg()
    if not ds: print("  (no dialog)")
    for w in ds:
        print("DIALOG",w.window_text(),w.class_name(), "enabled",w.is_enabled())
        if any(c.class_name()=="DirectUIHWND" for c in w.children()) : print(uiatext(w))
        else:
            t=A.texts(w)
            print(t)
            for c in w.descendants():
                if c.is_visible() and c.class_name()=="SysListView32": print("   LIST:"); print(lv(c))
    return ds
def lv(c,maxn=40):
    try:
        n=c.item_count(); cols=c.column_count(); r=[]
        for i in range(min(n,maxn)): r.append("     | "+" | ".join(c.item(i,k).text() for k in range(max(cols,1))))
        return "\n".join(r)+f"\n     ({n} rows)"
    except Exception as e: return "lv err "+repr(e)
def press(text, w=None):
    ws=[w] if w else dlg()+[A.win]
    for x in ws:
        if not x.is_enabled(): continue
        for c in x.descendants(class_name="Button"):
            if c.is_visible() and c.window_text().replace("&","").startswith(text):
                print(f"  -> press {c.window_text().splitlines()[0]!r} in {x.window_text()!r} enabled={c.is_enabled()}")
                c.click(); time.sleep(.9); return True
    print(f"  !! no button {text!r}"); return False
def maintext():
    print(A.texts())
    for c in A.win.descendants():
        if c.is_visible() and c.class_name()=="SysListView32": print("   LIST:"); print(lv(c))
def click(w,x,y): w.click_input(coords=(x,y)); time.sleep(.6)
def wfile(p,data):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True)
    p.write_bytes(data if isinstance(data,bytes) else data.encode())
def rnd(n): return random.randbytes(n)
def make(root,n=60,big=2,bigmb=3):
    root=Path(root)
    for i in range(n): wfile(root/f"Folder {i%6}"/f"doc {i:03d}.txt", f"document {i} {root.name}\n"*(20+i)+str(random.random()))
    for i in range(big): wfile(root/"Big"/f"film {i}.mp4", rnd(bigmb<<20))
def sha(p):
    h=hashlib.sha256()
    with open(p,"rb") as f:
        for b in iter(lambda:f.read(1<<20),b""): h.update(b)
    return h.hexdigest()
def tree(root,skip=()):
    r={}
    for b,ds,fs in os.walk(root):
        for f in fs:
            p=os.path.join(b,f); r[os.path.relpath(p,root)]=sha(p)
    return r
def onsum(drive):
    "set of sha on a drive's BRODALF folder"
    return set(tree(drive.root+"BRODALF").values()) if os.path.exists(drive.root+"BRODALF") else set()
def vis(*drives,src):
    s=tree(src)
    for d in drives:
        o=onsum(d); m=[k for k,v in s.items() if v not in o]
        print(f"  TRUTH {d.label}: {len(s)-len(m)}/{len(s)} of the PC's files on it; missing {m[:6]}")
def idle(maxs=60, quiet=False):
    "wait for job end: Stop button gone/disabled"
    t=time.time(); time.sleep(.5); n=0
    while time.time()-t<maxs:
        busy=False
        for c in A.win.descendants(class_name="Button"):
            if c.is_visible() and c.window_text().replace("&","")=="Stop" and c.is_enabled(): busy=True
        n=0 if busy else n+1
        if n>=3 : return
        time.sleep(.4)
    print("  !! still busy after",maxs)
def log():
    "log text"
    for c in A.win.descendants():
        if c.class_name().lower().startswith(("edit","richedit")) and len(c.window_text())>40: print("LOG",c.control_id(),c.window_text()[-2500:])
