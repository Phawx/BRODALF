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
                print("   DIALOG",repr(d.window_text()),"|"," / ".join(dict.fromkeys(t))[:700],"| buttons:",names)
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
                elif d.window_text() in ("BRODALF","Name this drive"): print("   PRESS Enter"); d.set_focus(); s.app.keys("{ENTER}")
                else: print("   PRESS Esc"); d.set_focus(); s.app.keys("{ESC}")
                did=True; time.sleep(1.2)
            except Exception as e: print("   (dialog gone)",e)
        return did
    def settle(s,press=None,most=120):
        t=time.time(); calm=0; nd=0
        while time.time()-t<most and calm<3:
            if nd<8 and s.dlg(press): calm=0; nd+=1; continue
            if s.running(): calm=0
            else: calm+=1
            time.sleep(.4)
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

TMP=Path("C:/lab-tmp"); TMP.mkdir(exist_ok=True)
def crop(s,name):
    from PIL import ImageGrab
    r=s.app.win.rectangle(); s.n+=1
    try: s.app.win.set_focus()
    except Exception: pass
    time.sleep(.4)
    ImageGrab.grab(all_screens=True).crop((r.left,r.top,r.right,r.top+ (r.bottom-r.top)*42//100)).save(OUT/f"{s.n:02d}-top-{name}.png")
def big(s):
    """the big button"""
    seen=False
    for c,t,e in s.top():
        if c!="Button": continue
        if t.replace("&","").startswith("Files at risk") : seen=True; continue
        if seen: return (t,e)
    return ("",False)
def pressbig(s,press=None,most=180):
    t,e=big(s); print("   BIG BUTTON:",repr(t),"" if e else "(grey)")
    if t.replace("&","") in("Change...","Add another drive...","Which drive to plug in...","Set up another drive...","") or not e: return None
    s.app.button(t.replace("&","")); time.sleep(1); s.settle(press,most); return t
def oracle(s,name,skip=()):
    """what the database claims against the bytes"""
    s.settle(); crop(s,name); bt=big(s)[0]
    s.app.close()
    f=TMP/"x.csv"; f.unlink(missing_ok=True)
    rc,o=cli("export",DBP,f,"--yes",quiet=True)
    rn,on=cli("need",DBP,quiet=True)
    print(f"   ORACLE {name}: need exit {rn}: {on.strip().splitlines()[0][:160] if on.strip() else ''} | big: {bt!r}")
    if not f.exists(): print("!!! no export",rc,o); s.app=App(str(DBP),wait=3); s.settle(); return
    pcn=tree(PC); seen=set(); short=0; bad=0
    held={l:set(t.values()) for l,t in Dold.items()}
    for row in list(csv.reader(open(f,encoding="utf-8-sig",newline="")))[1:]:
        p=os.path.join(row[0],row[1]).replace("\\","/")
        if row[4]!="no": continue
        k=os.path.relpath(p,PC).replace("\\","/"); seen.add(k)
        if k not in pcn: print("   (listed as there, not on PC now)",k); continue
        n=0
        for l in [x for x in row[6].split("; ") if x]:
            if l not in held: print("   (unknown drive)",l); continue
            if pcn[k] in held[l]: n+=1
            elif k not in skip: print("!!! CLAIMED ON",l,"BUT NOT THERE:",k); bad+=1
        if n<2: short+=1
    for k in pcn:
        if k not in seen: print("   ! on the PC, not in the list:",k)
    print(f"   files {len(pcn)}, short of 2 real copies {short}, false claims {bad}")
    if rn==0 and short: print("!!! NEED SAYS FINE, SHORT",short)
    if rn and not short: print("   (need not content though all is there):",on[:600])
    s.app=App(str(DBP),wait=3); s.settle()
def untilgreen(s,name,press=None,rounds=6):
    for i in range(rounds):
        if not pressbig(s,press): break
        drivecheck(ALL,name)
    oracle(s,name)
ALL=[]
def scan(s): s.app.button("Scan now"); time.sleep(.5); s.settle()
