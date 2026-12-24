from lab import *
import hashlib, random, traceback, time, shutil, re
from pathlib import Path
T0=time.time()
def step(name):
    print(f"\n######## [{time.time()-T0:.0f}s] {name}", flush=True)
def sha(p):
    try: return hashlib.sha256(open("\\\\?\\"+os.path.abspath(p),"rb").read()).hexdigest()
    except Exception as e: return "ERR "+str(e)
def tree(root):
    r={}
    for d,_,fs in os.walk(root):
        for f in fs:
            p=os.path.join(d,f); r[os.path.relpath(p,root)]=sha(p)
    return r
class Truth:
    """what is really on the drives, by content"""
    def __init__(s): s.on={}; s.ever={}   # drive label -> set of sha ; sha->first name
    def look(s,drv):
        s.on[drv.label]=set(v for k,v in tree(drv.root+"BRODALF").items() if k.lower().find("\\brodalf-")<0) if os.path.exists(drv.root+"BRODALF") else set()
    def pc(s,roots):
        cur={}
        for r in roots:
            for k,v in tree(r).items():
                cur[os.path.join(r,k)]=v; s.ever.setdefault(v,os.path.join(r,k))
        return cur
    def say(s,roots,drives=()):
        for d in drives:
            if os.path.exists(d.root): s.look(d)
        cur=s.pc(roots); n={}
        for p,h in cur.items():
            on=[l for l,x in s.on.items() if h in x]; n.setdefault(len(on),[]).append((p,on))
        lostever=[(v) for h,v in s.ever.items() if h not in cur.values() and not any(h in x for x in s.on.values())]
        print("TRUTH: files on PC",len(cur),"| by number of drives holding this exact content:",{k:len(v) for k,v in sorted(n.items())})
        for k in (0,1):
            if k in n and len(n[k])<=400: print(f"  on {k}:",[(os.path.basename(p),on) for p,on in n[k][:12]])
        if lostever: print("  older contents on no drive nor PC:",len(lostever),[os.path.basename(x) for x in lostever[:8]])
class A2(App):
    seen=set()
    def __init__(s,db=None,wait=4):
        super().__init__(db,wait); s.n=0
        for _ in range(3):
            if s.win.class_name()!="Brodalf" and any(c.class_name()=="#32770" for c in [s.win]): 
                break
            break
    def rebind(s):
        ws=[w for w in s.app.windows() if w.is_visible() and w.class_name() not in("#32770","tooltips_class32","#32768")]
        if ws: s.win=max(ws,key=lambda w:w.rectangle().width()*w.rectangle().height())
    def utext(s,h,limit=45):
        from pywinauto import Application
        try:
            a=Application(backend="uia").connect(process=s.p.pid); w=a.window(handle=h).wrapper_object(); r=[]
            for c in [w]+w.descendants():
                t=(c.window_text() or "").strip()
                if t: r.append(f"{c.element_info.control_type}: {t}")
                if len(r)>=limit: break
            return r
        except Exception as e: return ["uia fail "+str(e)[:200]]
    def dlg(s):
        return [w for w in s.app.windows() if w.is_visible() and w.handle!=s.win.handle and w.class_name() not in("tooltips_class32",) and w.rectangle().width()>60]
    def state(s,label,shot=True,log=12):
        s.rebind()
        print(f"--- WINDOW [{label}] alive={s.alive()}")
        for c in s.win.descendants():
            cn=c.class_name()
            if c.is_visible() and cn in("BrodalfHeader","BrodalfWarnings","BrodalfJob"):
                print("  ",cn,repr(c.window_text())); 
                print("      BTN", [b.window_text()+("" if b.is_enabled() else "(grey)") for b in c.descendants() if b.is_visible()])
            elif c.is_visible() and cn=="msctls_statusbar32":
                try: print("   status:",[t for t in c.texts() if t])
                except Exception: pass
            elif cn=="Edit" and log:
                t=c.window_text()
                if t.count("\n")>=1: print("   LOG:\n     "+"\n     ".join(t.strip().splitlines()[-log:]))
        for d in s.dlg():
            print("  DIALOG",d.class_name(),repr(d.window_text())); print("     ","\n      ".join(s.utext(d.handle)))
        if shot:
            s.__class__.N=getattr(s.__class__,"N",0)+1
            from PIL import ImageGrab
            rs=[s.win.rectangle()]+[d.rectangle() for d in s.dlg()]
            im=ImageGrab.grab(all_screens=True); b=(max(0,min(r.left for r in rs)),max(0,min(r.top for r in rs)),min(1920,max(r.right for r in rs)),min(1080,max(r.bottom for r in rs)))
            nm=f"{s.__class__.N:02}-{re.sub('[^a-z0-9]+','-',label.lower())}"[:60]; im.crop(b).save(OUT/f"{nm}.png"); print("   SHOT",nm)
        sys.stdout.flush()
    def press(s,*texts,quiet=False,main=True):
        ws=s.dlg()+([s.win] if main else [])
        for t in texts:
            for w in ws:
                for c in w.descendants(class_name="Button"):
                    tx=c.window_text().replace("&","")
                    if c.is_visible() and c.is_enabled() and tx.startswith(t):
                        try: c.click()
                        except Exception as e: print("click err",e)
                        time.sleep(1.2); print(f"   > pressed {tx!r}"); return tx
            # command links / task dialogs through UIA
            for w in s.dlg():
                try:
                    from pywinauto import Application
                    a=Application(backend="uia").connect(process=s.p.pid)
                    for c in a.window(handle=w.handle).descendants(control_type="Button"):
                        if (c.window_text() or "").replace("&","").startswith(t):
                            c.invoke(); time.sleep(1.2); print(f"   > invoked {c.window_text()!r}"); return t
                except Exception as e: pass
        if not quiet: print("   !! no button",texts)
        return None
    def next_text(s):
        for c in s.win.descendants(class_name="BrodalfHeader"):
            b=[x for x in c.descendants() if x.is_visible()]
            return [x.window_text() for x in b]
        return []
    def idle(s,t=120,settle=2.0):
        """until no Stop button in the job panel, or a dialog is up"""
        end=time.time()+t; q=0; time.sleep(.7)
        while time.time()<end:
            if not s.alive(): print("   !!! app is gone"); return False
            if s.dlg(): return True
            try: busy=any(c.is_visible() and c.is_enabled() and c.window_text().replace("&","")=="Stop" for c in s.win.descendants(class_name="Button"))
            except Exception: busy=True
            q=0 if busy else q+.3
            if q>=settle: return True
            time.sleep(.3)
        print("   !! still busy after",t); return False
    def path_dialog(s,path,ok):
        end=time.time()+25
        while time.time()<end:
            time.sleep(1)
            for w in s.dlg():
                try:
                    es=[c for c in w.descendants(class_name="Edit") if c.is_visible() and c.control_id() in(1152,1001,1148)]
                    if es and any(b.window_text().replace("&","").startswith(ok) for b in w.descendants(class_name="Button")):
                        time.sleep(1); es[-1].set_edit_text(str(path)); time.sleep(.5); h=w.handle
                        for b in w.descendants(class_name="Button"):
                            if b.is_visible() and b.window_text().replace("&","").startswith(ok):
                                b.click(); time.sleep(1.5)
                                if any(x.handle==h for x in s.dlg()): time.sleep(2)
                                if any(x.handle==h for x in s.dlg()): b.click(); time.sleep(2)
                                print("   > path",path,ok); return True
                except Exception as e: print("path_dialog",str(e)[:80])
        print("   !! no path dialog"); return False
    def tab(s,name):
        m={"files":0,"next":1,"local":2,"starred":3,"encrypt":4,"restore":5}[name]
        for c in s.win.descendants(class_name="SysTabControl32"):
            c.select(m); time.sleep(1.5); return
    def lists(s,n=40):
        for c in s.win.descendants(class_name="SysListView32"):
            if c.is_visible():
                try:
                    k=c.item_count(); cols=c.column_count(); print(f"   LIST id={c.control_id()} rows={k}")
                    for i in range(min(k,n)): print("     |"," | ".join(c.get_item(i,j).text() for j in range(cols)))
                except Exception as e: print("list err",str(e)[:100])
    def kill(s): s.p.kill(); s.p.wait(); time.sleep(1)
def attempt(f,*a,**k):
    try: return f(*a,**k)
    except Exception: traceback.print_exc(file=sys.stdout); sys.stdout.flush()

class FT(A2):
    def go(s,label,*prefs,t=150,maxd=6):
        """idle; answer dialogs with the first matching preference, else stop at Cancel/Close"""
        for k in range(maxd):
            s.idle(t)
            if not s.dlg(): break
            s.state(label+f" dialog{k}")
            if not s.press(*prefs,main=False,quiet=True) and not s.press("Not now","Later","Cancel","Close","OK",main=False): s.keys("{ESC}")
        s.idle(t); s.state(label)
    def big(s): 
        b=s.next_text(); print("   header buttons:",b)
        if b: s.press(b[0].replace("&",""))
    def risk(s,label):
        s.press("Files at risk"); time.sleep(1); s.state(label+" risk",log=0)
        s.lists_of(s.dlg()); s.press("Close",main=False)
    def lists_of(s,ws,n=25):
        for w in ws:
            for c in w.descendants(class_name="SysListView32"):
                try:
                    k=c.item_count(); cols=c.column_count(); print(f"   LIST rows={k}")
                    for i in range(min(k,n)): print("     |"," | ".join(c.get_item(i,j).text() for j in range(cols)))
                except Exception as e: print("list err",str(e)[:100])
    def tabs(s,label,names=("next","local","files"),n=15):
        for t in names: s.tab(t); s.state(label+" tab "+t,log=0); s.lists(n)
R=random.Random(7)
DOC=Path.home()/"Documents"/"Papers"
DB=Path.home()/"family.brodalf"
def mk(p,n): p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(R.randbytes(n))
def make_pc(PIC):
    for y in (2024,2025,2026):
        for i in range(25): mk(PIC/f"{y}"/f"IMG_{y}_{i:03}.jpg", R.randint(50_000,900_000))
    for t in ("Taxes","Letters","Work/Plans"):
        for i in range(20): mk(DOC/t/f"{t[:3]}{i:02}.docx", R.randint(2000,60000))
def newdb(app,PIC):
    app.press("New database")
    for p in (DOC,PIC): app.press("Add a folder"); app.path_dialog(p,"Choose")
    app.press("Next"); app.path_dialog(DB,"Save"); app.idle()
def setup_drive(app,label,mb=6000):
    d=Drive(label,mb=mb); [time.sleep(1) for _ in range(20) if not app.dlg()]; time.sleep(1); app.press("Set it up"); time.sleep(1); app.press("Set up drive"); [time.sleep(1) for _ in range(20) if not app.dlg()]; app.press("Back up now"); app.idle(); return d
def swap_letter(drv,new):
    old=drv.letters[0]; drv.plug(); diskpart([f"select volume {old}",f"remove letter={old}",f"assign letter={new}"]); drv.letters=[new]; time.sleep(2)
def run(*fs):
    for f in fs: step(f.__name__); attempt(f)

    
def _sel(s,name):
    s.tab("local")
    for c in s.win.descendants(class_name="SysListView32"):
        if c.is_visible():
            for i in range(c.item_count()):
                if c.get_item(i,0).text().startswith(name): c.get_item(i,0).click_input(); time.sleep(1); return True
def _pressx(s,text):
    for c in s.win.descendants(class_name="Button"):
        if c.is_visible() and c.window_text().replace("&","")==text:
            print("   > exact",text,"enabled",c.is_enabled()); c.click(); time.sleep(1.2); return True
    print("   !! no exact",text)
FT.sel=_sel; FT.pressx=_pressx
def warnbtns(app): return [c for w in app.win.descendants(class_name="BrodalfWarnings") for c in w.descendants(class_name="Button") if c.is_visible()]
def compare(label,want,roots):
    cur={}
    for i,r in enumerate(roots):
        for k,v in tree(r).items(): cur[(i,k)]=v
    f=lambda l:(len(l),l[:8])
    print("COMPARE",label,"wanted",len(want),"there",len(cur),"same",sum(cur.get(k)==v for k,v in want.items()),"MISSING",f([k[1] for k in want if k not in cur]),"DIFFER",f([k[1] for k in want if k in cur and cur[k]!=want[k]]),"EXTRA",f([k[1] for k in cur if k not in want]))
def snap(roots): return {(i,k):v for i,r in enumerate(roots) for k,v in tree(r).items()}
