from lab import *
import traceback, ctypes, hashlib, random, shutil
from ctypes import wintypes
u=ctypes.windll.user32
u.SendMessageW.restype=ctypes.c_ssize_t
u.SendMessageW.argtypes=[wintypes.HWND,ctypes.c_uint,ctypes.c_ssize_t,ctypes.c_ssize_t]
u.GetMenuItemCount.argtypes=[ctypes.c_void_p]
u.GetMenuStringW.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_wchar_p,ctypes.c_int,ctypes.c_uint]
u.GetMenuState.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_uint]
u.GetMenuItemRect.argtypes=[ctypes.c_void_p,ctypes.c_void_p,ctypes.c_uint,ctypes.POINTER(wintypes.RECT)]
A=[None]; N=[0]
T0=time.time()
def say(*a): print(f"[{time.time()-T0:6.1f}]",*a,flush=True)
def step(name):
    def deco(f):
        say("=== STEP",name)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
        return f
    return deco
def shot(name):
    from PIL import ImageGrab
    N[0]+=1; n=f"{N[0]:03d}-{name}"
    ImageGrab.grab(all_screens=True).save(OUT/f"{n}.png"); say("shot",n)
def tops():
    r=[]
    try:
        for w in A[0].app.windows():
            try:
                if w.is_visible(): r.append(w)
            except Exception: pass
    except Exception as e: say("tops",e)
    return r
def dlgs(): return [w for w in tops() if w.handle!=A[0].win.handle and w.class_name() in("#32770",) or (w.handle!=A[0].win.handle and w.window_text() and 'tooltip' not in w.class_name() and w.class_name()!='#32768')]
def popups():
    r=[]
    def cb(h,_):
        b=ctypes.create_unicode_buffer(64); u.GetClassNameW(h,b,64)
        if b.value=="#32768" and u.IsWindowVisible(h): r.append(h)
        return True
    P=ctypes.WINFUNCTYPE(ctypes.c_bool,ctypes.c_void_p,ctypes.c_void_p); u.EnumWindows(P(cb),0); return r
def popup_items(h=None):
    ps_=popups()
    if not ps_: return []
    m=u.SendMessageW(h or ps_[0],0x1E1,0,0); r=[]
    for i in range(u.GetMenuItemCount(m)):
        b=ctypes.create_unicode_buffer(600); u.GetMenuStringW(m,i,b,600,0x400)
        st=u.GetMenuState(m,i,0x400); rc=wintypes.RECT(); u.GetMenuItemRect(None,m,i,ctypes.byref(rc))
        r.append((b.value,st,(rc.left,rc.top,rc.right,rc.bottom)))
    return r
def show_popup():
    it=popup_items()
    for t,s,_ in it: print("     menu|",t,"(grey)" if s&3 else "")
    return it
def pick(text):
    from pywinauto import mouse
    for t,s,r in popup_items():
        if text in t.replace("&",""):
            mouse.click(coords=((r[0]+r[2])//2 if r[2]-r[0]<500 else r[0]+100,(r[1]+r[3])//2)); time.sleep(1); return t
    raise RuntimeError("no menu item "+text)
def dtext(w):
    s=[]
    if any(c.class_name()=="SHELLDLL_DefView" for c in w.descendants()): return "    (common file dialog)"
    for c in w.descendants():
        try:
            if c.is_visible() and c.window_text().strip(): s.append(f"    {c.class_name()}{'' if c.is_enabled() else '(grey)'} #{c.control_id()}: {c.window_text()!r}"[:1500])
        except Exception: pass
        try:
            if c.class_name()=="SysListView32" and c.is_visible():
                s+=lv(c)
        except Exception as e: s.append(f"    lv err {e}")
    if any("DirectUI" in c.class_name() for c in w.descendants()):
        try:
            for c in A[0].uia(w).descendants():
                t=c.window_text()
                if t.strip(): s.append(f"    <{c.element_info.control_type}> {t!r}")
        except Exception as e: s.append(f"    uia err {e}")
    return "\n".join(s)
def lv(c,maxn=30):
    n=c.item_count(); k=c.column_count(); s=[f"    LIST #{c.control_id()} {n} rows"]
    try: s.append("      "+" | ".join(x['text'] for x in c.columns()))
    except Exception: pass
    for i in range(min(n,maxn)):
        s.append("      "+" | ".join(c.get_item(i,j).text() for j in range(k)))
    return s
def dump(name,main=True):
    shot(name)
    for w in dlgs(): print(f"  DIALOG [{w.class_name()}] {w.window_text()!r}\n"+dtext(w))
    if main: print("  MAIN "+A[0].win.window_text()+"\n"+dtext(A[0].win))
    if popups(): show_popup()
    sys.stdout.flush()
def ctl(cid,w=None):
    for c in (w or A[0].win).descendants():
        if c.control_id()==cid: return c
def click(text,w=None):
    """presses a button in the front dialog, else main (also taskdialog via uia)"""
    ws=[w] if w else dlgs()+[A[0].win]
    for x in ws:
        for c in x.descendants():
            try:
                if c.is_visible() and c.is_enabled() and c.class_name() in("Button",) and c.window_text().replace("&","").startswith(text):
                    c.click_input(); time.sleep(1); return
            except Exception: pass
        if x.handle!=A[0].win.handle:
            try:
                for c in A[0].uia(x).descendants(control_type="Button"):
                    if c.window_text().replace("&","").startswith(text): c.click_input(); time.sleep(1); return
            except Exception as e: say("uia",e)
    raise RuntimeError("no button "+text)
def fdlg():
    for d in dlgs():
        try:
            if any(c.class_name() in("SHELLDLL_DefView","DUIViewWndClassName") for c in d.descendants()): return d
        except Exception: pass
def folder_dialog(path):
    """fills the common file/folder dialog and presses its OK button until it closes"""
    for _ in range(10):
        d=fdlg()
        if d: break
        time.sleep(.5)
    if not d: raise RuntimeError("no file dialog")
    print("  FILE DIALOG",repr(d.window_text()),"proposed:",[c.window_text() for c in d.descendants(class_name="Edit") if c.is_visible()],"button:",[c.window_text() for c in d.descendants(class_name="Button") if c.control_id()==1])
    time.sleep(1)
    for k in range(3):
        d=fdlg()
        if not d: return
        es=[c for c in d.descendants(class_name="Edit") if c.is_visible()]
        e=[c for c in es if c.control_id() in(1152,1148,1001)] or es
        e[-1].set_edit_text(str(path)); time.sleep(.6)
        [c for c in d.descendants(class_name="Button") if c.control_id()==1][0].click_input(); time.sleep(1.5)
    if fdlg(): shot("filedialog-stuck"); A[0].keys("{ESC}"); A[0].keys("{ESC}"); say("STUCK file dialog")
def idle(t=90,quiet=2):
    """waits until the Stop button is grey/hidden for a while"""
    t1=time.time(); q=time.time()
    while time.time()-t1<t:
        busy=False
        try:
            for c in A[0].win.descendants(class_name="Button"):
                if c.window_text().replace("&","").startswith("Stop") and c.is_visible() and c.is_enabled(): busy=True
        except Exception: pass
        if busy: q=time.time()
        if time.time()-q>quiet: return True
        time.sleep(.25)
    say("idle: timeout"); return False
def tab(n):
    A[0].win.set_focus(); A[0].keys("^%d"%n); time.sleep(1)
def start(db=None,wait=4):
    A[0]=App(db,wait=wait); return A[0]
HOME=Path(os.environ["USERPROFILE"])
DOC=HOME/"Documents"; PIC=HOME/"Pictures"
def wr(p,data):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(data if isinstance(data,bytes) else data.encode())
def mkfiles():
    random.seed(1)
    for i in range(120): wr(DOC/f"Letters/letter {i:03d}.txt", f"letter {i}\n"*random.randint(5,400))
    for i in range(40): wr(DOC/f"Taxes/{2020+i%5}/receipt {i}.pdf", random.randbytes(random.randint(20000,200000)))
    wr(DOC/"Budget 2026.xlsx", random.randbytes(80000)); wr(DOC/"Notes.txt","hello\n")
    for i in range(60): wr(PIC/f"{2023+i%3}/IMG_{i:04d}.jpg", random.randbytes(random.randint(1000000,4000000)))
    wr(PIC/"Holiday/Café Zürich.jpg", random.randbytes(1500000))
def shas(root):
    r={}
    for d,_,fs in os.walk(root):
        for f in fs:
            p=os.path.join(d,f)
            try: r[p]=hashlib.sha256(open(p,'rb').read()).hexdigest()
            except Exception as e: r[p]=str(e)
    return r
def missing(drive,roots=None):
    """source files whose content is on no file of drive"""
    have=set(shas(drive).values()); m=[]
    for r in roots or (DOC,PIC):
        m+=[p for p,h in shas(r).items() if h not in have and not p.lower().endswith("desktop.ini")]
    return m
def compare(d,name):
    m=missing(d.root); say(f"BYTES on {name}: {len(m)} source files not there", m[:8])
def log():
    for c in A[0].win.descendants():
        if c.class_name() in("Edit","RICHEDIT50W","RichEdit20W") and len(c.window_text())>200: return c.window_text()
def cleanup():
    shutil.rmtree(OUT/"x",ignore_errors=True)
