from lab import *
import hashlib, shutil, random, re, traceback, json, csv, io
PC=Path("C:/Users/Public/pc"); DBP=Path("C:/Users/Public/db/family.brodalf")
def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def tree(top):
    r={}
    for a,dn,fn in os.walk(top):
        if "$RECYCLE" in a or "System Volume" in a: continue
        for f in fn:
            p=os.path.join(a,f)
            try: r[os.path.relpath(p,top).replace("\\","/")]=sha(p)
            except OSError as e: r[os.path.relpath(p,top).replace("\\","/")]="unreadable"
    return r
def w(rel,data,t=None):
    p=PC/rel; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(data if isinstance(data,bytes) else data.encode())
    if t: os.utime(p,(t,t))
APPF=re.compile(r"(^|/)(catalog-r|checksums-r|newest-copies-r|READ ME|BRODALF\.media|brodalf-)|\.brodalf-tmp$")
Dold={}
def dfiles(d): return {k:v for k,v in tree(d.root).items() if not APPF.search(k)}
def drivecheck(ds,why):
    for d in ds:
        if not os.path.exists(d.root): continue
        n=dfiles(d); o=Dold.get(d.label,{})
        for k,v in o.items():
            if n.get(k)!=v and not (v in n.values()): print("!!! DRIVE FILE GONE",d.label,k,why)
        Dold[d.label]=n
def truth(ds=None):
    """each PC file: which drives hold its bytes (as last seen)"""
    r={}
    for k,h in tree(PC).items(): r[k]=[l for l,t in Dold.items() if h in t.values()]
    return r
def uiatexts(h):
    from pywinauto import Desktop
    x=Desktop(backend="uia").window(handle=h); r=[];b=[]
    for c in x.descendants():
        t=c.element_info.control_type; n=c.window_text()
        if t in("Text","Edit","Document","Hyperlink","CheckBox","RadioButton") and n: r.append(n)
        if t=="Button" and n and n not in("Close","Minimize","Maximize"): b.append(c)
    return r,b
class S:
    def __init__(s): s.app=App(str(DBP),wait=4); s.n=0
    def shot(s,name): s.n+=1; s.app.shot(f"{s.n:02d}-{name}")
    def top(s):
        """what the window says"""
        r=[]
        for c in s.app.win.descendants():
            try:
                if c.is_visible() and c.window_text().strip() and c.class_name() not in("SysTreeView32",): r.append((c.class_name(),c.window_text().strip(),c.is_enabled()))
            except Exception: pass
        return r
    def say(s,name=""):
        print(f"--- window [{name}]")
        for c,t,e in s.top(): print("   ",c,"" if e else "(grey)",repr(t[-700:]))
    def dlg(s,press=None,quiet=False):
        """one round: print and answer each dialog; press: list of button prefixes to prefer"""
        did=False
        for d in s.app.dialogs():
            try:
                if d.class_name() in ("tooltips_class32",) or not d.is_enabled(): continue
                t,b=uiatexts(d.handle); names=[x.window_text() for x in b]
                if not t and not b: continue
                print("   DIALOG",repr(d.window_text()),"|"," / ".join(t)[:1500],"| buttons:",names)
                s.shot("dlg")
                c=None
                for p in press or []:
                    for x in b:
                        if x.window_text().replace("&","").startswith(p): c=x; break
                    if c: break
                if c: print("   PRESS",c.window_text()); 
                if c:
                    try: c.invoke()
                    except Exception: c.click_input()
                else: print("   PRESS Enter"); d.set_focus(); s.app.keys("{ENTER}")
                did=True; time.sleep(1.2)
            except Exception as e: print("   (dialog gone)",e)
        return did
    def settle(s,press=None,most=120):
        t=time.time(); calm=0
        while time.time()-t<most and calm<3:
            if s.dlg(press): calm=0; continue
            if s.running(): calm=0
            else: calm+=1
            time.sleep(.7)
        if calm<3: print("!!! NOT SETTLED"); s.shot("notsettled")
    def running(s):
        for c in s.app.win.descendants(class_name="Button"):
            try:
                if c.is_visible() and c.window_text().replace("&","").startswith("Stop") and c.is_enabled(): return True
            except Exception: pass
        return False
steps=[]
def step(f): steps.append(f); return f
def runall():
    for f in steps:
        print("\n=====",f.__name__,time.strftime("%H:%M:%S"),flush=True)
        try: f()
        except Exception: traceback.print_exc(); print("!!! STEP FAILED",f.__name__)
        sys.stdout.flush()
