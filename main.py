from lab import *
import hashlib, os, random, time, traceback, threading
from pathlib import Path
T0=time.time(); W=Path("C:/w"); W.mkdir(exist_ok=True); rnd=random.Random(7)
def step(name):
    def deco(fn):
        print("\n########## "+name+"  t=%.0f"%(time.time()-T0),flush=True)
        try: fn()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return deco
def D(a,b): return [f"Documents/d{i%5}/doc{i}.txt" for i in range(a,b)]
def P(a,b): return [f"Pictures/p{i}.jpg" for i in range(a,b)]
class World:
    def __init__(s,name):
        s.name=name; s.pc=Path(f"C:/{name}"); s.db=W/f"{name}.brodalf"; s.good={}
        s.red=Drive("Red"+name,mb=1500); s.blue=Drive("Blue"+name,mb=1500)
        for r in D(0,120): s.write(r,(r+" v1 ").encode()*20)
        for r in P(0,80): s.write(r,rnd.randbytes(5000))
        cli("new",s.db,s.pc/"Documents",s.pc/"Pictures"); cli("drive",s.db,s.red.root,"Red"); cli("drive",s.db,s.blue.root,"Blue"); cli("backup",s.db,"--plugged","--scan"); s.blue.unplug(); s.good=s.snap()
    def write(s,r,b,good=False):
        p=s.pc/r; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b)
        if good: s.good[r]=b
    def snap(s): return {p.relative_to(s.pc).as_posix():p.read_bytes() for p in s.pc.rglob("*") if p.is_file()}
    def enc(s,rs):
        for r in rs: s.write(r,rnd.randbytes(300))
    def got(s,out,label,only=None):
        o=Path(out); g={p.relative_to(o).as_posix():p.read_bytes() for p in o.rglob("*") if p.is_file()} if o.exists() else {}
        wrong=[k for k in g if k in s.good and g[k]!=s.good[k]]; extra=[k for k in g if k not in s.good]; miss=[k for k in (only or s.good) if k not in g]
        print(f"== TRUTH {label}: {len(g)} files; not the last good contents {len(wrong)} {wrong[:8]}; extra {len(extra)} {extra[:3]}; missing {len(miss)} {miss[:5]}")
from pywinauto import Desktop
from pywinauto import Application
def wins(app):
    d=app.dialogs(); hs=[w for w in d if w.rectangle().width()>60] or [app.win]
    a=Application(backend="uia").connect(process=app.p.pid)
    return [a.window(handle=w.handle).wrapper_object() for w in hs]
def isdlg(app): return bool([w for w in app.dialogs() if w.rectangle().width()>60])
SEEN=("Line up","Line down","Page up","Page down","Minimize","Maximize","View Slider","Filter dropdown")
def dump(app,name):
    app.shot(name)
    for w in wins(app):
        t=[]
        try:
            for c in w.descendants():
                n=c.window_text()
                if n and n not in SEEN and c.element_info.control_type in ("Text","Button","Edit","CheckBox","RadioButton","Hyperlink","ListItem","Document") and len(t)<60: t.append(f"   {c.element_info.control_type}: {n[:900]!r}{'' if c.is_enabled() else ' (grey)'}")
        except Exception as e: t.append(repr(e))
        print(f"-- [{name}] window {w.window_text()!r} {w.class_name()}"); print("\n".join(t))
    print("-- log:", "\n   ".join(applog(app)[-14:]))
    sys.stdout.flush()
def applog(app):
    try: return open(os.path.expandvars(r"%LOCALAPPDATA%\BRODALF\brodalf.log"),encoding="utf-8",errors="replace").read().splitlines()
    except Exception as e: return [repr(e)]
def press(app,text):
    for w in wins(app):
        for c in w.descendants():
            try:
                if c.element_info.control_type in ("Button","Hyperlink","CommandLink") and c.window_text().replace("&","").startswith(text) and c.is_enabled():
                    print("press",repr(c.window_text()[:80]))
                    try: c.click_input()
                    except Exception: c.invoke()
                    time.sleep(1.5); return True
            except Exception: pass
    print("NO BUTTON",text); return False
def pick(app,path):
    os.makedirs(path,exist_ok=True); time.sleep(1)
    app.keys(path.replace("/","\\")); time.sleep(.5); app.keys("{ENTER}"); time.sleep(1.5)
    for w in wins(app):
        if any(c.window_text()=="Choose this folder" for c in w.descendants(control_type="Button")): press(app,"Choose this folder"); time.sleep(1); break
def idle(app,sec=60):
    for _ in range(sec*2):
        time.sleep(.5)
        try:
            if not any(c.is_visible() and c.is_enabled() and c.window_text().replace("&","").startswith("Stop") for c in app.win.descendants(class_name="Button")): break
        except Exception: pass
    time.sleep(1.5)
def drivethrough(app,first,dest,tag,choose=None):
    """presses a restore button, answers what is asked, puts it into dest"""
    press(app,first); dump(app,tag+"-1")
    for i in range(6):
        ws=wins(app)
        if not isdlg(app): break
        names=[c.window_text() for w in ws for c in w.descendants(control_type="Button")]
        if any(n.startswith("Choose this folder") for n in names): pick(app,dest); dump(app,f"{tag}-picked{i}"); continue
        ok=False
        for t in (choose or [])+["The PC is clean","This PC is clean","Restore them","Restore","Go on","OK","Close","Yes"]:
            if any(n.replace("&","").startswith(t) for n in names): 
                ok=press(app,t); dump(app,f"{tag}-after{i}"); break
        if not ok: break
    idle(app); dump(app,tag+"-end")
def tabs(app,n): app.win.set_focus(); app.keys("^%d"%n); time.sleep(1)

@step("de")
def _():
    w=World("one"); time.sleep(3)
    w.enc(D(30,100)+P(0,60))
    app=App(w.db,wait=8); idle(app)
    app.menu("View->Language->Deutsch"); time.sleep(3); idle(app)
    tabs(app,6); dump(app,"de-tab")
    press(app,"Alles wiederherstellen"); dump(app,"de-only-changed"); app.keys("{ESC}"); time.sleep(1)
    app.close()
    cli("backup",w.db,"Red","--scan","--accept-changes"); time.sleep(3)
    for r in D(28,40): w.write(r,b"later work")
    cli("backup",w.db,"Red","--scan"); time.sleep(2)
    app=App(w.db,wait=8); idle(app); tabs(app,6)
    press(app,"Ge\u00e4nderte Dateien wiederherstellen"); dump(app,"de-later"); app.keys("{ESC}"); time.sleep(1); app.close()
print("total",time.time()-T0)
