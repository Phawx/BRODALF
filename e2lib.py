from lab import *
import hashlib, random, traceback, time, shutil, re
from pathlib import Path
T0=time.time()
def step(name):
    print(f"\n######## [{time.time()-T0:.0f}s] {name}", flush=True)
def sha(p):
    try: return hashlib.sha256(open("\\\\?\\"+str(p),"rb").read()).hexdigest()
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
    def utext(s,h,limit=80):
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
        if shot: s.n+=1; s.shot(f"{s.n:02}-{re.sub('[^a-z0-9]+','-',label.lower())}"[:60]) if False else s.shot(re.sub('[^a-z0-9]+','-',label.lower())[:60])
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
        time.sleep(1.5)
        for w in s.dlg():
            es=[c for c in w.descendants(class_name="Edit") if c.is_visible() and c.control_id() in(1152,1001,1148)]
            if es:
                es[-1].set_edit_text(str(path)); time.sleep(.5)
                for b in w.descendants(class_name="Button"):
                    if b.is_visible() and b.window_text().replace("&","").startswith(ok): b.click(); time.sleep(1.5); print("   > path",path,ok); return True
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
