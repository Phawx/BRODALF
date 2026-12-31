from lab import *
import hashlib, traceback, random, shutil, datetime
N=[0]
def sha(p):
    h=hashlib.sha256()
    with open("\\\\?\\"+os.path.abspath(str(p)),"rb") as f:
        for b in iter(lambda:f.read(1<<20),b""): h.update(b)
    return h.hexdigest()
def tree(d, skip=()):
    r={}
    for b,ds,fs in os.walk(os.path.abspath(str(d))):
        ds[:]=[x for x in ds if not x.startswith("My ") and x not in ("System Volume Information","$RECYCLE.BIN") and x not in skip]
        for f in fs:
            p=os.path.join(b,f)
            try: r[os.path.relpath(p,str(d)).replace("\\","/")]=sha(p)
            except OSError as e: r[os.path.relpath(p,str(d)).replace("\\","/")]="ERR"
    return r
def holds(drive, roots):
    """which PC files have no whole copy on the drive"""
    have=set(v for k,v in tree(drive).items())
    miss=[]
    for r in roots:
        for k,v in tree(r).items():
            if v not in have and not k.lower().endswith("desktop.ini"): miss.append(os.path.basename(str(r))+"/"+k)
    return miss
def step(name):
    def d(f):
        print(f"\n===== {time.strftime('%H:%M:%S')} STEP {name}",flush=True)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return d
_u=None
def U():
    global _u
    if _u is None:
        from pywinauto import Desktop
        _u=Desktop(backend="uia")
    return _u
class A(App):
    def __init__(self,db=None):
        from pywinauto import Application
        self.p=subprocess.Popen([EXE]+([str(db)] if db else [])); self.app=None
        for i in range(60):
            time.sleep(1)
            try:
                self.app=self.app or Application(backend="win32").connect(process=self.p.pid,timeout=5)
                ws=[w for w in self.app.windows() if w.is_visible() and w.class_name()=="BrodalfMain"]
                if ws: self.win=ws[0]; time.sleep(2); print("window after",i+1,"s",self.win.window_text()); return
            except Exception as e: pass
        raise RuntimeError("no window in 60 s; poll "+str(self.p.poll()))
    def tops(self): 
        try: return [w for w in self.app.windows() if w.is_visible() and w.handle!=self.win.handle and w.window_text()!="" and w.is_enabled()]
        except Exception: return []
    def text(self,w):
        r=[];b=[]
        try:
            for c in w.descendants():
                if not c.is_visible(): continue
                t=c.window_text()
                if not t: continue
                if c.class_name()=="Button": b.append(t.replace("&",""))
                else: r.append(t)
            if w.class_name()=="#32770" and not (r or b) or (w.class_name()=="#32770" and any(c.class_name()=="DirectUIHWND" for c in w.descendants())):
                for c in U().window(handle=w.handle).descendants():
                    t=c.window_text(); k=c.element_info.control_type
                    if not t: continue
                    (b if k in("Button","CheckBox","RadioButton") else r).append(t)
        except Exception as e: r.append("ERR "+repr(e))
        o=[]
        for x in r:
            if x not in o:o.append(x)
        return o,b
    def main(self,maxn=40):
        """texts of the main window"""
        L=[]
        for c in self.win.descendants():
            try:
                if c.is_visible():
                    t=c.window_text().strip()
                    if t and t not in L and c.class_name() not in("SysTreeView32",): L.append(t)
            except Exception: pass
        print("MAIN:"); 
        for t in L[:maxn]: print("   |",t[:900].replace("\r\n"," / "))
    def press(self,w,label):
        for c in w.descendants():
            if c.class_name()=="Button" and c.is_visible() and c.window_text().replace("&","").startswith(label):
                w.set_focus(); c.click(); time.sleep(.8); return True
        for c in U().window(handle=w.handle).descendants():
            if c.window_text().replace("&","").startswith(label) and c.element_info.control_type in("Button","CheckBox","RadioButton"):
                try:c.invoke()
                except Exception: c.click_input()
                time.sleep(.8); return True
        return False
    def busy(self):
        try:
            for c in self.win.descendants(class_name="Button"):
                if c.is_visible() and c.window_text().replace("&","") in("Stop","Stopping..."): return True
        except Exception: pass
        return False
    def drain(self,prefer=(),quiet=4,limit=240,tag="",folder=None,cap=14):
        """answer dialogs with the first of `prefer` that fits; stop when none for `quiet` s and no job"""
        t0=time.time(); last=time.time(); said=[]
        while time.time()-t0<limit:
            if not self.alive(): print("!!! APP DIED",self.p.poll()); return
            ds=self.tops()
            if ds:
                w=ds[-1]; txt,b=self.text(w); N[0]+=1; said.append(1)
                if len(said)>cap: print("drain: too many dialogs"); return
                if any(x.startswith("Choose this folder") for x in b):
                    print("FOLDER DIALOG", [t for t in txt if len(t)>40][:4], "->", folder); self.shot(f"{N[0]:03d}-{tag}-folder")
                    if folder:
                        os.makedirs(folder,exist_ok=True); folder_dialog(self,folder)
                    else: self.press(w,"Cancel")
                    last=time.time(); continue
                self.shot(f"{N[0]:03d}-{tag or 'dlg'}")
                print(f"DIALOG {N[0]:03d} [{w.window_text()}] {' / '.join(txt)[:2500]}\n   BUTTONS {b}")
                for p in prefer:
                    if any(x.startswith(p) for x in b):
                        print("   -> press",p); self.press(w,p); break
                else:
                    print("   -> no preferred; Esc"); 
                    try: w.set_focus(); self.keys("{ESC}")
                    except Exception as e: print(e)
                time.sleep(1); last=time.time(); continue
            if self.busy(): last=time.time()
            elif time.time()-last>quiet: return
            time.sleep(.3)
        print("drain: time limit")
    def head(self):
        """verdict area by UIA"""
        try:
            L=[]
            for c in U().window(handle=self.win.handle).descendants():
                t=(c.window_text() or "").strip().replace("\r\n"," / ")
                if t and t not in L and c.element_info.control_type in ("Text","Custom","Pane","Group","Hyperlink","Image","ProgressBar","StatusBar"): L.append(t[:700])
            print("HEAD:",*L[:30],sep="\n   : ")
        except Exception as e: print("head",e)
    def log(self,n=14):
        try:
            t=[c for c in self.win.descendants(class_name="Edit") if c.control_id()==102][0].window_text(); print("LOG:",*t.split("\r\n")[-n:],sep="\n   . ")
        except Exception as e: print("log",e)
    def snap(self,tag,maxn=25):
        N[0]+=1; self.shot(f"{N[0]:03d}-{tag}"); (self.main(maxn) if maxn else None); self.log()
def same(a,b,tag=""):
    a,b=tree(a),tree(b); dk=lambda d:{k:v for k,v in d.items() if not k.lower().endswith("desktop.ini")}
    a,b=dk(a),dk(b); print(f"COMPARE {tag}: want {len(a)} got {len(b)} missing {[k for k in a if k not in b][:6]} wrong {[k for k in a if k in b and a[k]!=b[k]][:6]} extra {[k for k in b if k not in a][:6]}")
def days(n): print(ps(f"Set-Date (Get-Date).AddDays({n})").strip())
def check(drives,roots):
    for d in drives:
        try:
            m=holds(d.root,roots); print(f"BYTES {d.label}: {len(m)} PC files have no whole copy there",m[:8])
        except Exception as e: print("BYTES",d.label,e)
def folder_dialog(a,path,ok="Choose this folder"):
    time.sleep(1.5); w=a.tops()[-1]; print("folder dlg:",w.window_text())
    from pywinauto.keyboard import send_keys
    w.set_focus()
    e=[c for c in w.descendants(class_name="Edit") if c.is_visible()][-1]
    e.set_edit_text(path); time.sleep(.5)
    a.press(w,ok); time.sleep(1.5)
H=Path(os.environ["USERPROFILE"]); DOC=H/"Documents"; PIC=H/"Pictures"
def mk(seed=1,ndoc=150,nphoto=60):
    R=random.Random(seed)
    for i in range(ndoc):
        d=DOC/["Letters","Work/2024","Work/2025","Taxes","School/Anna"][i%5]; d.mkdir(parents=True,exist_ok=True)
        (d/f"doc {i:03d}.txt").write_text(f"document {i}\n"+"".join(R.choice("abcdefghij klmnop\n") for _ in range(R.randint(200,6000))),encoding="utf-8")
    for i in range(nphoto):
        d=PIC/["Holiday 2023","Birthday"][i%2]; d.mkdir(parents=True,exist_ok=True)
        (d/f"IMG_{i:04d}.jpg").write_bytes(b"\xff\xd8\xff\xe0\0\x10JFIF"+R.randbytes(R.randint(50000,400000)))
