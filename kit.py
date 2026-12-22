from lab import *
import hashlib, traceback, shutil, random, re
from pywinauto import Application, Desktop
from pywinauto.keyboard import send_keys
W=r"C:\work"; DB=W+r"\my.brodalf"
def sha(p): return hashlib.sha256(open(p,"rb").read()).hexdigest()
def tree(d):
    r={}
    for b,_,fs in os.walk(d):
        for f in fs:
            p=os.path.join(b,f); r[os.path.relpath(p,d)]=sha(p)
    return r
def cmp(a,b,la="a",lb="b"):
    A,B=tree(a) if isinstance(a,str) else a, tree(b) if isinstance(b,str) else b
    m=[k for k in A if k not in B]; x=[k for k in B if k not in A]; d=[k for k in A if k in B and A[k]!=B[k]]
    print(f"CMP {la}({len(A)}) vs {lb}({len(B)}): missing {len(m)} {m[:6]}, extra {len(x)} {x[:6]}, differ {len(d)} {d[:6]}")
    return not(m or x or d)
def put(p,data):
    os.makedirs(os.path.dirname(p),exist_ok=True)
    with open(p,"wb") as f: f.write(data)
def files(n=120,mb=0):
    R=random.Random(1)
    for i in range(n): put(rf"{W}\Documents\y{i%4}\doc {i:03}.txt",R.randbytes(1500+i*10))
    for i in range(30): put(rf"{W}\Photos\2024\IMG_{i:04}.jpg",R.randbytes(200000))
    for i in range(mb): put(rf"{W}\Photos\video\clip{i:02}.mp4",R.randbytes(1<<20)*32)
SEEN=[]
class A(App):
    def dialogs(self): return [w for w in App.dialogs(self) if "tooltip" not in w.class_name()]
    def scan(self): self.menu("Tools->Scan the backup roots for changes now"); self.idle()
    def allback(self): self.menu("Tools->Back up to every plugged-in drive"); self.idle()
    def det(self,cid=104):
        c=self.rows(cid)
        for i in range(c.item_count()): print("   det",[c.get_item(i,j).text() for j in range(c.column_count())])
    def uiw(self,h): return Application(backend="uia").connect(process=self.p.pid).window(handle=h)
    def fulldlg(self):
        r=[]
        for w in self.dialogs():
            try:
                t=[]
                for e in self.uiw(w.handle).descendants():
                    ct=e.element_info.control_type; n=e.element_info.name
                    if ct in("Text","Button","CheckBox","RadioButton","Edit","ListItem","Hyperlink","DataItem","ComboBox","TreeItem","ProgressBar") and n: t.append(f"    {ct}: {n}")
                if any("Choose this folder" in x or "Button: Organize" in x for x in t): t=["    (folder picker)"]
                r.append(f"  DIALOG {w.class_name()} {w.window_text()!r} enabled={w.is_enabled()}\n"+"\n".join(t[:80]))
            except Exception as ex: r.append(f"  DIALOG {w.window_text()!r} err {ex}")
        return "\n".join(r)
    def log(self,n=8):
        for c in self.win.descendants(class_name="Edit"):
            if c.control_id()==102: return "\n".join("    | "+x for x in c.window_text().splitlines()[-n:])
    def see(self,name,n=8):
        print(f"--- {name}"); 
        try: self.shot(name)
        except Exception as e: print("shot",e)
        d=self.fulldlg(); L=d.splitlines()
        L=[x for x in L if not re.match(r"    (Button: (Line|Page|Column|Close|Minimize|Maximize)|ListItem)",x)]
        print("\n".join(L[:45]))
        for x in (self.log(400) or "").splitlines():
            if x not in SEEN: SEEN.append(x); print(x)
    def press(self,text,wait=1.0,quiet=False):
        for w in reversed(self.dialogs()):
            if not w.is_enabled(): continue
            try:
                for e in self.uiw(w.handle).descendants():
                    if e.element_info.control_type in("Button","CheckBox","RadioButton","Hyperlink") and (e.element_info.name or "").replace("&","").startswith(text):
                        try: e.invoke()
                        except Exception:
                            try: e.toggle()
                            except Exception: e.click_input()
                        time.sleep(wait); print(f"PRESS {text!r}"); return True
            except Exception as ex: print("press err",ex)
        if not quiet: print(f"!! no button {text!r}; dialogs:\n{self.fulldlg()}")
        return False
    def folder(self,path):
        for w in self.dialogs():
            if w.class_name()=="#32770":
                for c in w.descendants(class_name="Edit"):
                    if c.is_visible() and c.is_enabled():
                        c.set_text(path); time.sleep(.5)
                        for b in w.descendants(class_name="Button"):
                            if b.window_text().replace("&","") in("Choose this folder","Select Folder","OK","Save","Open"): b.click(); time.sleep(1.5); print("FOLDER",path); return True
        print("!! no folder dialog\n"+self.fulldlg()); return False
    def busy(self):
        try: return any(c.is_visible() and c.window_text().replace("&","")=="Stop" for c in self.win.descendants(class_name="Button"))
        except Exception: return False
    def idle(self,t=120):
        e=time.time()+t; same=0; last=None
        while time.time()<e:
            x=self.log(4); b=self.busy(); same=same+1 if(x==last and not b) else 0; last=x
            if same>=4 : return
            time.sleep(.4)
        print("!! idle timeout")
    def tab(self,n): self.win.set_focus(); self.keys("^%d"%n); time.sleep(.8)
    def cmd(self,id): self.win.post_message(0x111,id,0); time.sleep(1.2)
    def flow(self,name,*bs):
        for i,b in enumerate(bs):
            self.see(f"{name}-{i}")
            if b.startswith("@"): self.folder(b[1:])
            elif b.startswith("#"): self.keys(b[1:])
            else: self.press(b)
        self.idle(); self.see(f"{name}-end")
    def clear(self):
        for _ in range(6):
            if not self.dialogs(): return
            print("CLEAR",[w.window_text() for w in self.dialogs()]); self.keys("{ESC}"); time.sleep(.6)
    def sel(self,*path):
        self.tab(1); t=[c for c in self.win.descendants(class_name="SysTreeView32")][0]
        t.get_item(list(path)).select(); time.sleep(.8)
    def rows(self,cid):
        for c in self.win.descendants(class_name="SysListView32"):
            if c.control_id()==cid:
                n=c.item_count(); print(f"list {cid}: {n} rows"); return c
    def row(self,cid,text,click="select"):
        c=self.rows(cid)
        for i in range(c.item_count()):
            t=c.get_item(i).text()
            if text in t:
                it=c.get_item(i); it.ensure_visible(); r=it.rectangle(area="text")
                c.click_input(button="right" if click=="right" else "left",coords=((r.left+r.right)//2,(r.top+r.bottom)//2),double=click=="double"); time.sleep(.8); print("ROW",t); return True
        print("!! no row",text,[c.get_item(i).text() for i in range(min(40,c.item_count()))]); return False
    def alltext(self,cid):
        for c in self.win.descendants():
            if c.control_id()==cid: return c.window_text()
    def maxi(self): self.win.maximize(); time.sleep(1)
    def kill(self): self.p.kill(); self.p.wait()
def step(f,*a):
    global LAST
    print(f"\n======== {f.__name__}  [{time.strftime('%H:%M:%S')}]")
    try: return f(*a)
    except Exception: traceback.print_exc(file=sys.stdout)

def base(n=120,mb=0,rmb=1500,bmb=1500,backup=True):
    global R,B
    files(n,mb); os.makedirs(W+r"\out",exist_ok=True)
    R=Drive("Red",mb=rmb); B=Drive("Blue",mb=bmb)
    cli("new",DB,W+r"\Documents",W+r"\Photos",quiet=True); cli("scan",DB,quiet=True)
    cli("drive",DB,R.root,"Red","--location","Box 1",quiet=True); cli("drive",DB,B.root,"Blue","--location","Box 2",quiet=True)
    if backup: cli("backup",DB,"--plugged",quiet=True)
    return R,B
def src():
    return {**{"Documents\\"+k:v for k,v in tree(W+r"\Documents").items()},**{"Photos\\"+k:v for k,v in tree(W+r"\Photos").items()}}
def out(n): p=W+"\\out\\"+n; os.makedirs(p,exist_ok=True); return p
def damage_(d,names):
    for b,_,fs in os.walk(d.root+"BRODALF"):
        for f in fs:
            if f in names:
                p=os.path.join(b,f); st=os.stat(p)
                with open(p,"r+b") as h: h.seek(700); h.write(b"\0BAD\0")
                os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns)); print("damaged",p)
def copies(d):
    r={}
    for b,_,fs in os.walk(d.root+"BRODALF"):
        for f in fs: r[os.path.join(b,f)[len(d.root):]]=os.path.getsize(os.path.join(b,f))
    return r
