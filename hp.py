from lab import *
import hashlib, traceback, random, shutil
HOME=Path(os.environ["USERPROFILE"]); DOCS=HOME/"Documents"; PICS=HOME/"Pictures"
n=[0]; T0=time.time()
A=[None]
import threading,faulthandler
def _wd():
    time.sleep(330); print("!!! WATCHDOG"); sys.stdout.flush(); faulthandler.dump_traceback(all_threads=True,file=sys.stdout); 
    try:
        from PIL import ImageGrab; ImageGrab.grab().save(OUT/"watchdog.png")
    except Exception: pass
    sys.stdout.flush(); os._exit(0)
threading.Thread(target=_wd,daemon=True).start()
def mk(p,size,seed):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(random.Random(seed).randbytes(size))
def files(big=0):
    for i in range(120): mk(DOCS/f"Work/2026/note {i:03}.docx",3000+i*37,i)
    for i in range(30): mk(DOCS/f"Taxes/tax {i:02}.pdf",50000+i*999,1000+i)
    mk(DOCS/"letter to Anna.docx",12345,5001); mk(DOCS/"Übersicht größer.xlsx",22345,5002)
    for i in range(40): mk(PICS/f"Holiday/IMG_{i:04}.jpg",1500000+i*1111,2000+i)
    for i in range(big): mk(PICS/f"Video/clip {i}.mp4",60_000_000,3000+i)
def h(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def srcs():
    r={}
    for b in (DOCS,PICS):
        for p in b.rglob("*"):
            if p.is_file() and p.name.lower()!="desktop.ini" and "My backups.brodalf" not in p.name and not {"My Music","My Pictures","My Videos"}&set(p.parts):
                try: r[str(p)]=h(p)
                except Exception as e: r[str(p)]="ERR "+str(e)
    return r
def truth(*drives):
    """for each source file: on how many of the plugged drives its exact bytes are"""
    s=srcs(); on=[]
    for d in drives:
        hs={h(p) for p in (Path(d.root)/"BRODALF").rglob("*") if p.is_file() and not p.name.endswith((".exe",".tmp",".brodalf"))} if (Path(d.root)/"BRODALF").exists() else set()
        miss=[k for k,v in s.items() if v not in hs]; on.append(miss)
        print(f"  TRUTH {d.label}: {len(s)-len(miss)} of {len(s)} source files have their bytes on it; missing: {[Path(m).name for m in miss][:8]}")
    print("  TRUTH files on all these drives:",sum(1 for k in s if not any(k in m for m in on)),"of",len(s))
def dtext(w):
    r=[]
    try:
        for c in w.descendants():
            t=c.window_text()
            if c.is_visible() and len(t)>1500: t="..."+t[-1500:]
            if c.is_visible() and t and c.class_name() not in("ScrollBar","ComboBox","ToolbarWindow32","SysTreeView32","NamespaceTreeControl","SHELLDLL_DefView"): r.append(f"  {c.class_name()}{'' if c.is_enabled() else '(grey)'}: {t!r}")
    except Exception as e: r.append("err "+str(e))
    if w.class_name()=="#32770":
        try:
            from pywinauto import Application
            u=Application(backend="uia").connect(handle=w.handle).window(handle=w.handle)
            for e in u.descendants():
                if e.element_info.control_type in("Text","Edit","ListItem","CheckBox","Hyperlink") and e.window_text(): r.append("  uia "+e.element_info.control_type+": "+repr(e.window_text()))
        except Exception as e: r.append("  uia err "+str(e)[:200])
    return "\n".join(r[:150])
last=[""]
def see(name,main=True):
    n[0]+=1; a=A[0]; print(f"--- [{time.time()-T0:.0f}s] {n[0]:02}-{name}")
    try: a.shot(f"{n[0]:02}-{name}")
    except Exception as e: print("shot err",e)
    if not a.alive(): print("!!! APP IS DEAD", a.p.poll()); return
    for w in a.dialogs(): print(f" DIALOG [{w.class_name()}] {w.window_text()!r}\n"+dtext(w))
    if main:
        t="\n".join(l for l in dtext(a.win).split("\n") if not any(q in l for q in ("Scan now","'&Check drive","&Restore...","&Drives...","Settin&gs","Star it","Encrypt it...'","What to leave","More ▾")))
        try:
            from pywinauto import Application
            u=Application(backend="uia").connect(handle=a.win.handle).window(handle=a.win.handle)
            for e in u.descendants():
                k=e.element_info.control_type
                if k in("ListItem","Hyperlink","TreeItem","ProgressBar","DataItem","Pane","Custom","Group") and e.window_text() and e.is_visible(): t+="\n  uia "+k+": "+repr(e.window_text()[:400])
        except Exception as e: t+="\n uia err "+str(e)[:200]
        print(" MAIN "+repr(a.win.window_text())+"\n"+t)
    sys.stdout.flush()
def press(t,main=True):
    a=A[0]
    for w in a.dialogs()+([a.win] if main else []):
        for c in w.descendants():
            try:
                if c.class_name()=="Button" and c.is_visible() and c.window_text().replace("&","").startswith(t):
                    if not c.is_enabled(): print(f" button {t!r} is GREY"); return False
                    print(f" press {c.window_text()!r} in {w.window_text()!r}"); c.click(); time.sleep(1.2); return True
            except Exception as e: print("press err",e)
    print(f" !! no button {t!r}"); return False
def has(t):
    a=A[0]
    return any(c.class_name()=="Button" and c.is_visible() and c.window_text().replace("&","").startswith(t) for w in a.dialogs()+[a.win] for c in w.descendants())
def typepath(p,btn):
    a=A[0]; t=time.time(); done=False
    while time.time()-t<25:
        hit=None
        for w in a.dialogs():
            if w.class_name()!="#32770": continue
            try:
                bs=[c for c in w.descendants(class_name="Button") if c.window_text().replace("&","").startswith(btn)]
                eds=[c for c in w.descendants(class_name="Edit") if c.is_visible() and c.is_enabled()]
                if bs and eds: hit=(w,bs[0],eds[-1])
            except Exception as e: print("tp",e)
        if not hit:
            if done: return True
            if time.time()-t>6: break
            time.sleep(.4); continue
        try:
            time.sleep(1); hit[2].set_edit_text(str(p)); time.sleep(.6); hit[1].click(); print(" typed",p,"and pressed",btn); done=True; time.sleep(1.5)
        except Exception as e: print("tp2",e)
    print(" !! no path dialog for",btn); return False
def idle(maxs=120):
    """until no job: the Stop button is gone or grey for 2s"""
    t=time.time(); q=0
    while time.time()-t<maxs:
        a=A[0]
        if not a.alive(): print("!!! dead"); return
        busy=False
        try:
            for c in a.win.descendants(class_name="Button"):
                if c.is_visible() and c.is_enabled() and c.window_text().replace("&","").startswith("Stop"): busy=True
        except Exception: busy=True
        q=0 if busy else q+1
        if q>=4 or a.dialogs(): break
        time.sleep(.5)
    print(f" idle after {time.time()-t:.1f}s")
def tab(k): A[0].win.set_focus(); A[0].keys("^%d"%k); time.sleep(1)
def step(f):
    print(f"\n===== STEP {f.__name__} [{time.time()-T0:.0f}s]")
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout); 
    sys.stdout.flush()

def flow(prefs, secs=60, tag="flow"):
    """answers dialogs in turn; stops when idle and none is up"""
    t=time.time(); quiet=0; k=0
    while time.time()-t<secs and k<12:
        a=A[0]
        if not a.alive(): print("!!! APP DEAD"); return
        ds=a.dialogs()
        if any(w.class_name()=="#32768" for w in ds): print(" popup menu up: Esc"); a.keys("{ESC}"); k+=1; continue
        if ds:
            quiet=0; k+=1; see(tag,False)
            for p in prefs:
                if has(p) and any(c.class_name()=="Button" and c.window_text().replace("&","").startswith(p) for w in a.dialogs() for c in w.descendants()):
                    press(p,False); break
            else:
                print(" (no wanted answer: OK/Close)"); 
                for p in ("OK","Close","Not now","Cancel"):
                    if press(p,False): break
            time.sleep(.8); continue
        busy=any(c.is_visible() and c.is_enabled() and c.window_text().replace("&","").startswith("Stop") for c in a.win.descendants(class_name="Button"))
        quiet=0 if busy else quiet+1
        if quiet>5: break
        time.sleep(.5)
    print(f" flow done in {time.time()-t:.1f}s, {k} dialogs")
def folder(p):
    Path(p).mkdir(parents=True,exist_ok=True); r=typepath(p,"Choose this folder"); time.sleep(1); return r
def cmp(dst,what=None):
    dst=Path(dst); s=srcs() if what is None else what
    hs={}
    for p in dst.rglob("*"):
        if p.is_file(): hs.setdefault(h(p),[]).append(str(p.relative_to(dst)))
    miss=[k for k,v in s.items() if v not in hs]
    print(f"  RESTORED into {dst}: {sum(len(v) for v in hs.values())} files; {len(s)-len(miss)} of {len(s)} wanted contents there; missing {[Path(m).name for m in miss][:10]}")
SETUP=["Set it up as a backup drive","Set up drive","Back up now","OK","Save","Not now"]
def newdb(paths,save=None):
    press("New database")
    for p in paths:
        press("Add",False); typepath(p,"Choose this folder")
    see("newdb",False); press("Next",False)
    if save: typepath(save,"Save")
    else: see("save-default",False); press("Save",False)
    flow(["OK"],60,"after-save"); see("scanned")

def every(): A[0].win.set_focus(); A[0].menu("Tools->Back up to every plugged-in drive")
