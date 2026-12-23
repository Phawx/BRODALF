"""Shared helpers for my runs."""
from lab import *
import traceback, hashlib, ctypes, os, random, shutil, time, subprocess
from ctypes import wintypes
import pywinauto
from pywinauto import Desktop
from pywinauto.keyboard import send_keys
from PIL import ImageGrab
U=ctypes.windll.user32
N=[0]
def step(name, f, *a, **k):
    print(f"\n===== {name}", flush=True)
    try: return f(*a, **k)
    except Exception: traceback.print_exc(); shot("ERR-"+name.replace(" ","_")[:30])
def shot(name):
    N[0]+=1; n=f"{N[0]:02d}-{name}"
    ImageGrab.grab(all_screens=True).save(OUT/f"{n}.png"); print("shot", n, flush=True)
def fg(): return U.GetForegroundWindow()
def wtext(h):
    b=ctypes.create_unicode_buffer(4000); U.GetWindowTextW(h,b,4000); return b.value
def keys(k, t=.5): send_keys(k, with_spaces=True, pause=.02); time.sleep(t)
def typ(s, t=.4):
    s="".join("{"+c+"}" if c in "+^%~(){}[]" else c for c in s); keys(s,t)
def tops(pid=None):
    r=[]
    CB=ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(h,l):
        p=wintypes.DWORD(); U.GetWindowThreadProcessId(h,ctypes.byref(p))
        if U.IsWindowVisible(h) and (pid is None or p.value==pid):
            c=ctypes.create_unicode_buffer(200); U.GetClassNameW(h,c,200)
            if wtext(h) or c.value=="#32770": r.append((h,c.value,wtext(h)))
        return True
    U.EnumWindows(CB(cb),0); return r
def dump(h):
    """every child: class, text"""
    r=[]
    CB=ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(c,l):
        if U.IsWindowVisible(c):
            b=ctypes.create_unicode_buffer(200); U.GetClassNameW(c,b,200)
            t=ctypes.create_unicode_buffer(8000); U.SendMessageW(c,0xD,8000,t)
            if t.value: r.append(f"   {U.GetDlgCtrlID(c)} {b.value} {'' if U.IsWindowEnabled(c) else '(grey) '}{t.value!r}")
        return True
    U.EnumChildWindows(h,CB(cb),0); return f"[{wtext(h)}]\n"+"\n".join(r)
def td(h):
    """texts of a task dialog through UIA"""
    try:
        w=Desktop(backend="uia").window(handle=h); return "\n".join(f"   {c.element_info.control_type}: {c.window_text()!r}" for c in w.descendants() if c.window_text())
    except Exception as e: return f"uia failed {e}"
def say(pid=None):
    for h,c,t in tops(pid):
        if c=="#32770": print("--dialog", repr(t)); print(dump(h)); print(td(h), flush=True)
def front(h):
    U.ShowWindow(h,9) if U.IsIconic(h) else 0
    U.SetForegroundWindow(h); time.sleep(.3)
def wait_dialog(pid, t=20, not_=()):
    e=time.time()+t
    while time.time()<e:
        d=[x for x in tops(pid) if x[1]=="#32770" and x[0] not in not_]
        if d: return d[0]
        time.sleep(.2)
    return None
def press(h, text):
    """click a button by its text through UIA (task dialogs) or win32"""
    w=Desktop(backend="uia").window(handle=h)
    for c in w.descendants():
        if c.element_info.control_type in ("Button","CheckBox","RadioButton","Hyperlink") and c.window_text().replace("&","").startswith(text):
            c.click_input(); time.sleep(.8); return True
    print("no button", text); print(td(h)); return False
def pick(path, t=1.2):
    """answers the Explorer file/folder dialog in front"""
    time.sleep(.8); typ(path); shot("picker"); keys("{ENTER}", t)
def res(w,h):
    print(ps(f"Set-DisplayResolution -Width {w} -Height {h} -Force")); time.sleep(3)
def tree_hash(root):
    r={}
    for p,_,fs in os.walk(root):
        if "System Volume" in p or "RECYCLE" in p: continue
        for f in fs:
            q=os.path.join(p,f); r[os.path.relpath(q,root)]=hashlib.sha256(open(q,"rb").read()).hexdigest()
    return r
def own_files(base=r"C:\Users\Public\Home"):
    random.seed(4)
    W="holiday tax letter invoice garden recipe school plan budget photo".split()
    for d,n,ext,sz in (("Documents",60,".docx",30000),(r"Documents\Taxes 2025",25,".pdf",80000),("Pictures",40,".jpg",400000),(r"Pictures\2024 Café",30,".jpg",300000)):
        p=os.path.join(base,d); os.makedirs(p,exist_ok=True)
        for i in range(n):
            open(os.path.join(p,f"{W[i%10]} {i+1}{ext}"),"wb").write(random.randbytes(random.randint(100,sz)))
    return base
