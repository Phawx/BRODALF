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
                
                if not c.is_enabled(): return False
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
def cur(): return A
def pick(path):
    "type a path in the front file/folder dialog"
    time.sleep(1.2)
    A.keys("%d" if False else "")if False else None
    for w in dlg():
        if not w.is_enabled(): continue
        ed=[c for c in w.descendants(class_name="Edit") if c.is_visible() and c.is_enabled()]
        bt=[c for c in w.descendants(class_name="Button") if c.is_visible() and c.window_text().replace("&","") and c.control_id()==1]
        if ed and bt:
            e=[c for c in ed if c.control_id() in (1152,1148,1001)] or ed
            e[-1].set_edit_text(str(path).replace("/","\\")); time.sleep(.5); bt[0].click(); time.sleep(1.5)
            print("  picked",path); return True
    print("  !! no file dialog"); return False
BORING={"&Scan now","&Check drive...","&Restore...","&Drives...","Settin&gs...","&Refresh"}
def body():
    "the tab's texts, short"
    for c in A.win.descendants():
        if not c.is_visible(): continue
        cn=c.class_name(); t=c.window_text()
        if cn=="SysListView32": print("   LIST:"); print(lv(c))
        elif cn=="SysTreeView32" or cn=="SysHeader32": pass
        elif t and t not in BORING:
            print(f"  {cn[:9]}#{c.control_id()}{'' if c.is_enabled() else ' (grey)'}: {t[-1500:]!r}")
def tab(n): 
    A.win.set_focus(); A.keys("^%d"%n); time.sleep(.8)
def go(seq, prefix="", maxn=8, wait=60):
    "answer dialogs in order: seq of button starts; dump each"
    for i,t in enumerate(seq):
        dd(); shot(f"{prefix}{i}")
        if t: press(t)
        time.sleep(.8)
def menupop():
    "text of the popup menu open now"
    from pywinauto import Desktop
    from pywinauto import Application
    r=[]
    for w in Desktop(backend="uia").windows(class_name="#32768"):
        for e in w.descendants(): r.append("    M: "+e.window_text())
    print("\n".join(r) or "  (no popup)")
def toolbar(text):
    "press a toolbar button that opens a menu (post, not send)"
    for c in A.win.descendants(class_name="Button"):
        if c.is_visible() and c.window_text().replace("&","").startswith(text):
            c.click_input(); time.sleep(.8); return
    print("  !! no",text)
def closeall():
    for i in range(6):
        d=dlg()
        if not d: return
        A.keys("{ESC}")
def maxi(): 
    A.win.maximize(); time.sleep(.6)

LAST=[None]
_body=body
def body():
    import io, contextlib
    b=io.StringIO()
    with contextlib.redirect_stdout(b): _body()
    t=b.getvalue()
    if t==LAST[0]: print("  (window text same as before)"); return
    LAST[0]=t; print(t)
def popup(text, name):
    "press a button that pops a menu; dump; leave open"
    toolbar(text); shot(name); menupop()
def choose(start):
    "press an item of the open popup menu"
    from pywinauto import Desktop
    for w in Desktop(backend="uia").windows(class_name="#32768"):
        for e in w.descendants():
            if e.window_text().replace("&","").startswith(start):
                print("  -> menu item",e.window_text()); e.click_input(); time.sleep(1); return True
    print("  !! no menu item",start); return False
SEEN=set(); LOGN=[""]
def body(rows=9, allb=False):
    for c in A.win.descendants():
        if not c.is_visible(): continue
        cn=c.class_name(); t=c.window_text(); i=c.control_id()
        if cn=="SysListView32": print(lv(c,rows))
        elif cn in("SysTreeView32","SysHeader32"): pass
        elif i==102: newlog()
        elif cn=="Button" and i in (125,707) or i==705: print(f"  HEADBTN#{i}{'' if c.is_enabled() else ' (grey)'}: {t!r}")
        elif t and (cn!="Button" or allb or (i,t,c.is_enabled()) not in SEEN):
            SEEN.add((i,t,c.is_enabled()))
            if cn!="Button" and (i,t) in SEEN: print(f"  #{i} (as before)"); continue
            SEEN.add((i,t))
            print(f"  {cn[:9]}#{i}{'' if c.is_enabled() else ' (grey)'}: {t[-1500:]!r}")
def newlog():
    for c in A.win.descendants():
        if c.control_id()==102 and c.class_name()=="Edit":
            t=c.window_text(); o=LOGN[0]
            n=t[len(o):] if t.startswith(o) else t[-3000:]
            LOGN[0]=t
            for l in n.splitlines(): print("  LOG",l)
def setup_drive(d, name=None, prefix="set", passw=None, hide=False, test=False):
    time.sleep(3.5); shot(prefix+"-plugged"); dd()
    press("Set it up"); 
    for w in dlg():
        if w.window_text()=="Name this drive":
            for c in w.descendants():
                if c.control_id()==1001 and name: c.set_edit_text(name)
                if passw is not None and c.control_id()==1003: c.click()
            time.sleep(.4)
            if hide:
                for c in w.descendants():
                    if c.control_id()==1006: c.click()
            shot(prefix+"-name")
    press("Set up drive"); time.sleep(1); shot(prefix+"-after"); dd()
def newdb(roots, db):
    press("New database"); 
    for r in roots: press("Add a folder"); pick(r)
    press("Next"); pick(db); idle()
def end(name, rows=9):
    "job end"
    idle(100); shot(name); dd(); newlog()
def lvselect(ctrlid, text):
    "click the row starting with text"
    for c in A.win.descendants():
        if c.is_visible() and c.class_name()=="SysListView32" and (ctrlid is None or c.control_id()==ctrlid):
            for i in range(c.item_count()):
                if c.item(i,0).text().startswith(text):
                    c.item(i).ensure_visible(); c.item(i).click_input(); time.sleep(.6); return c
    print("  !! no row",text)
def head():
    "the big header buttons and warning bar buttons"
    for c in A.win.descendants(class_name="Button"):
        i=c.control_id()
        if c.is_visible() and (i in (125,707) or i>=700): print(f"  HEAD#{i}{'' if c.is_enabled() else ' (grey)'}: {c.window_text()!r}")
def big():
    for c in A.win.descendants(class_name="Button"):
        if c.is_visible() and c.control_id()==125:
            print("  BIG ->",c.window_text()); c.click(); time.sleep(1); return True
    print("  no big button"); return False
def scan(n="scan"):
    press("Scan now"); end(n)
def treesel(name):
    for c in A.win.descendants():
        if c.class_name()=="SysTreeView32" and c.is_visible():
            for r in c.roots():
                if r.text().startswith(name): r.click_input(); time.sleep(.8); return True
    print("  !! no tree",name); return False
def answer(*seq, name="a"):
    "press these in turn, dumping each time"
    for i,t in enumerate(seq):
        shot(f"{name}{i}"); dd(); 
        if t and not press(t): print("   (stopped answering)"); return False
        time.sleep(1)
    return True
def cmp(src_t, dst):
    d=tree(dst); have=set(d.values()); m=[k for k,v in src_t.items() if v not in have]
    same=[k for k in src_t if d.get(k)==src_t[k]]
    print(f"  TRUTH restore into {dst}: {len(d)} files there; {len(src_t)-len(m)}/{len(src_t)} contents present, {len(same)} at the same path; missing {m[:8]}; extra {[k for k in d if k not in src_t][:8]}")
_dd=dd
def dd():
    "skip file pickers' noise"
    ds=dlg()
    if not ds: print("  (no dialog)")
    for w in ds:
        if any(c.window_text() in("Navigation Pane","Address Band Root","Search Box") or c.class_name() in("Address Band Root","DUIViewWndClassName") for c in w.descendants()):
            st=[c.window_text() for c in w.descendants() if c.is_visible() and c.class_name() in("Static","Button","Edit") and c.window_text()]
            print("FILE PICKER",repr(w.window_text()),st); continue
        print("DIALOG",repr(w.window_text()), "" if w.is_enabled() else "(behind)")
        if any(c.class_name()=="DirectUIHWND" for c in w.children()) : print(uiatext(w))
        else:
            for c in w.descendants():
                if not c.is_visible(): continue
                if c.class_name()=="SysListView32": print("   LIST:"); print(lv(c,25))
                elif c.window_text(): print(f"    {c.class_name()[:8]}{'' if c.is_enabled() else '(grey)'}: {c.window_text()[:1500]!r}")
    return ds
def closemenu():
    from pywinauto import Desktop
    for i in range(4):
        if not Desktop(backend="win32").windows(class_name="#32768"): return
        A.keys("{ESC}")
_closeall=closeall
def closeall():
    closemenu()
    for i in range(6):
        d=[w for w in dlg() if w.is_enabled()]
        if not d: return
        try: d[0].set_focus()
        except Exception: pass
        A.keys("{ESC}")
def ondrive(d, note=""):
    "what is truly on the drive now, vs src"
    pass
LV=[None]
_lv=lv
def lv(c,maxn=40):
    t=_lv(c,maxn)
    if t==LV[0]: return "     (list as before)"
    LV[0]=t; return t
