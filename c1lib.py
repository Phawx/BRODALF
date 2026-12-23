from lab import *
import hashlib, random, traceback, shutil, threading
from datetime import datetime
import win32gui, win32con
T0=time.time()
_n=[0]
def P(*a): print(f"[{time.time()-T0:6.1f}]",*a, flush=True)
def step(f):
    P("=== STEP",f.__name__)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout); sys.stdout.flush()
    return f
def snap(app,name,texts=False):
    _n[0]+=1; app.shot(f"{_n[0]:03d}-{name}")
    if texts: dump(app)
def dump(app, main=False):
    for d in app.dialogs(): 
        if d.class_name() in("tooltips_class32",):continue
        if isfile(d): print("FILE DIALOG",d.window_text()); continue
        print(f"[{d.class_name()}] {d.window_text()!r}")
        for c in d.descendants():
            if c.is_visible() and c.window_text() and c.class_name() not in("SysListView32","DirectUIHWND"): print("  ",c.control_id(),c.class_name(),"" if c.is_enabled() else "(grey)",repr(c.window_text()[:700]))
        if d.class_name()=="#32770" and not isfile(d):
            try:
                k=0
                for x in app.uia(d).descendants():
                    if x.element_info.control_type in("Text","Hyperlink") and x.window_text() and x.parent().element_info.control_type!="DataItem" and (k:=k+1)<25: print("   UIA:",x.window_text()[:1500])
            except Exception as e: print("uia",e)
    if main: print(app.texts()[:6000])
    sys.stdout.flush()
def modal(app): return [d for d in app.dialogs() if d.class_name() not in("tooltips_class32","#32768","ComboLBox","IME")]
def bt(w): return [(c,c.window_text().replace("&","")) for c in w.descendants() if c.class_name()=="Button" and c.is_visible()]
AL={'OK':('Set up drive','Set the passphrase','Set passphrase')}
def ans(app,text,wait=15,must=True):
    end=time.time()+wait
    while True:
        for d in modal(app):
            try:
                for c,t in bt(d):
                    if t.startswith((text,)+AL.get(text,())) and c.is_enabled():
                        P("press",repr(t),"in",repr(d.window_text())); 
                        
                        try: d.set_focus()
                        except Exception: pass
                        win32gui.PostMessage(c.handle,win32con.BM_CLICK,0,0); time.sleep(.9); return True
            except Exception as e: pass
        if time.time()>end:
            if must: P("NO BUTTON",text); dump(app)
            return False
        time.sleep(.3)
def idle(app,t=120,quiet=2.0):
    end=time.time()+t; q=None
    time.sleep(.7)
    while time.time()<end:
        try: st=[c for c in app.win.descendants(class_name="Button") if c.is_visible() and c.window_text().replace("&","") in("Stop","Parar","Detener","Stopp","Stoppen","Anhalten")and c.is_enabled()]
        except Exception: st=[1]
        if st: q=None
        else:
            q=q or time.time()
            if time.time()-q>quiet: return True
        if modal(app): time.sleep(.4); return True
        time.sleep(.25)
    P("still busy after",t); return False
def isfile(d):
    try: return bool(d.descendants(class_name="DUIViewWndClassName")) or bool(d.descendants(class_name="SHELLDLL_DefView"))
    except Exception: return False
def filedlg(app,path):
    end=time.time()+8; d=None
    while time.time()<end and not d:
        for x in modal(app):
            if isfile(x): d=x
        time.sleep(.4)
    if not d: P("no file dialog"); dump(app); return
    time.sleep(.8)
    es=[e for e in d.descendants(class_name="Edit") if e.is_visible()]
    P("filedlg",repr(d.window_text()),"proposed",[e.window_text() for e in es])
    e=[c for c in es if c.control_id() in(1148,1001,1152)] or es
    e[0].set_edit_text(str(path)); time.sleep(.4)
    c=[c for c,t in bt(d) if c.control_id()==1][0]; win32gui.PostMessage(c.handle,win32con.BM_CLICK,0,0); time.sleep(1.5)
def log(app):
    for e in app.win.descendants(class_name="Edit"):
        t=e.window_text()
        if "\n" in t: return t
    return ""
def cmd(app,i): app.win.post_message(0x111,i,0); time.sleep(1.0)
def sha(p):
    h=hashlib.sha256()
    with open(p,"rb") as f:
        while b:=f.read(1<<20): h.update(b)
    return h.hexdigest()
def tree(r):
    r=Path(r); return {str(p.relative_to(r)):sha(p) for p in r.rglob("*") if p.is_file()}
def drive_hashes(root):
    b=Path(root)/"BRODALF"; s={}
    for p in b.rglob("*"):
        if p.is_file(): s.setdefault(sha(p),[]).append(str(p.relative_to(b)))
    return s
def cmp(a,b,msg):
    m=[k for k in a if k not in b]; d=[k for k in a if k in b and a[k]!=b[k]]; x=[k for k in b if k not in a]
    P(msg,"same",len(a)-len(m)-len(d),"missing",m[:6],len(m),"differs",d[:6],len(d),"extra",x[:6],len(x))
def covered(src,root,msg):
    h=drive_hashes(root); a=tree(src); m=[k for k in a if a[k] not in h]; P("DRIVE",msg,"holds",len(a)-len(m),"of",len(a),"lacks",m[:8])
def shift(days):
    ps(f"Set-Date (Get-Date).AddDays({days})"); P("clock now",datetime.now())
rnd=random.Random(5)
U=Path(os.environ["USERPROFILE"]); DOC=U/"Documents"/"Work"; PIC=U/"Pictures"/"Family"
def mk(p,n=None):
    p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(rnd.randbytes(n or rnd.randint(200,60000)))
def files():
    for y in(2023,2024,2025):
        for i in range(60): mk(DOC/f"{y}"/f"Bericht über Ärger {i:02d}.docx")
        for i in range(20): mk(DOC/f"{y}"/"Rechnungen & Belege"/f"invoice {y}-{i:03d}.pdf")
    mk(DOC/("A very long folder name that goes on and on "*3).strip()/("long file name "*8+".txt"))
    mk(DOC/"Taxes"/"2025"/"secret return.xlsx"); mk(DOC/"thesis.docx",90000); mk(DOC/"empty.txt",1); (DOC/"empty.txt").write_bytes(b"")
    (DOC/"Empty folder").mkdir(exist_ok=True)
    for a in("Summer 2024","Weihnachten","Baby"):
        for i in range(15): mk(PIC/a/f"IMG_{i:04d}.JPG",rnd.randint(1_000_000,3_000_000))
def main(app):
    """the main window in short: buttons, statics, header state"""
    v=[c for c in app.win.descendants() if c.is_visible()]
    print("MAIN",repr(app.win.window_text()),"| buttons:",[("" if c.is_enabled() else "~")+c.window_text().replace("&","") for c in v if c.class_name()=="Button" and c.window_text()])
    for c in v:
        if c.class_name() in("Static","Edit","BrodalfWarnings","msctls_statusbar32") and c.window_text() and "\n" not in c.window_text(): print("   ",c.class_name(),repr(c.window_text()[:400]))
    try:
        for x in app.uia().descendants():
            n=x.element_info.name or ""
            if x.element_info.class_name in("BrodalfHeader","BrodalfJob","BrodalfWarnings") and n: print("   UIA",x.element_info.class_name,n[:900])
    except Exception as e: print(e)
    sys.stdout.flush()
def lnames(app):
    for l in app.win.descendants(class_name="SysListView32"):
        if l.is_visible():
            print("LIST id",l.control_id(),"rows",l.item_count()); 
            nc=l.column_count()
            print("   H:",[l.get_column(i)["text"] for i in range(nc)])
            for r in range(min(l.item_count(),12)): print("   ",[l.get_item(r,c).text() for c in range(nc)])
    sys.stdout.flush()

def _close(self):
    self.win.post_message(0x10); t=time.time()
    try: self.p.wait(8); P("closed in",round(time.time()-t,1)); return
    except Exception: pass
    try: snap(self,"NOT-CLOSED",True)
    except Exception as e: print(e)
    self.p.kill(); self.p.wait()
App.close=_close
