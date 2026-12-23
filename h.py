from lab import *
import hashlib, traceback, random, shutil, threading, signal
T0=time.time()
STEPS=[]
def step(name):
    def deco(f):
        t=time.time(); print(f"\n===== {name}  (at {t-T0:.0f}s)", flush=True)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        print(f"===== end {name}: {time.time()-t:.1f}s", flush=True)
    return deco
def c(*a, n=60, **k):
    k["quiet"]=True; t=time.time(); r=cli(*a,**k); L=r[1].replace("\r\n","\n").splitlines()
    L=[l.split("\r")[-1] for l in L]
    print(f"$ brodalf-cli {' '.join(map(str,a))}\n"+"\n".join(l[:300] for l in (L if len(L)<=n else L[:n//2]+["  ....."]+L[-n//2:]))+f"\n[exit {r[0]}, {time.time()-t:.1f}s]\n",flush=True); return r
def sums(p):
    r={}; b="\\\\?\\"+os.path.abspath(p)
    for d,ds,fs in os.walk(b):
        for f in fs:
            q=os.path.join(d,f); r[os.path.relpath(q,b)]=hashlib.sha256(open(q,"rb").read()).hexdigest()
    return r
def cmp(a,b,name=""):
    miss=[k for k in a if k not in b]; diff=[k for k in a if k in b and a[k]!=b[k]]; extra=[k for k in b if k not in a]
    print(f"  COMPARE {name}: {len(a)} expected, missing {len(miss)} {miss[:5]}, different {len(diff)} {diff[:5]}, extra {len(extra)} {extra[:5]}",flush=True)
def enc(p, ext=".locked", keep=()):
    n=0
    for d,ds,fs in os.walk(p):
        if "System Volume Information" in d or "$RECYCLE" in d: continue
        for f in fs:
            if f in keep: continue
            q=os.path.join(d,f); s=os.path.getsize(q)
            try:
                os.chmod(q,0o666); open(q+".tmpx","wb").write(os.urandom(min(s,1<<20)+64)); os.remove(q); os.rename(q+".tmpx",q+ext); n+=1
            except OSError as e: print("enc",q,e)
    print("encrypted",n,"files under",p)
def mkfiles(root, n=60, sub=3):
    for s in range(sub):
        p=Path(root)/f"folder {s}"; p.mkdir(parents=True,exist_ok=True)
        for i in range(n): (p/f"file {i}.txt").write_text(f"{root} {s} {i} v1 "+"z"*random.randint(0,300))
def dd(a,name=None):
    for w in a.dialogs():
        try:
            print("DIALOG:",repr(w.window_text()),w.class_name(),w.rectangle())
            try:
                for e in a.uia(w).descendants():
                    t=e.window_text(); k=e.friendly_class_name()
                    if t and k not in("TitleBar","ScrollBar"): print("   ",k,repr(t[:600]))
            except Exception as x: print("   uia:",x); print(a.texts(w)[:3000])
        except Exception as x: print("dd",x)
    if name: a.shot(name)
def press(a,text):
    for w in a.dialogs():
        try:
            for e in a.uia(w).descendants():
                t=e.window_text().replace("&","")
                if e.friendly_class_name() in("Button","CommandLink","Hyperlink","MenuItem") and t.startswith(text):
                    print("press",repr(t[:80])); 
                    try: e.invoke()
                    except Exception: e.click_input()
                    time.sleep(1.2); return True
        except Exception as x: print("press",x)
    print("NO BUTTON",text); return False
def idle(a,maxs=90):
    t=time.time(); time.sleep(1); k=0
    while time.time()-t<maxs and k<3:
        b=False
        for x in a.win.descendants(class_name="Button"):
            try:
                if x.is_visible() and x.is_enabled() and x.window_text().replace("&","").startswith("Stop"): b=True
            except Exception: pass
        k=0 if b else k+1; time.sleep(.5)
def tx(a,m=5000):
    s=a.texts(); print(s[:m],flush=True)
