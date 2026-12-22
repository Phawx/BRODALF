from lab import *
import os, traceback, ctypes, random, shutil, winreg
import win32gui, win32con, win32ui, win32api
from ctypes import wintypes
U=ctypes.windll.user32
try: ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception as e: print(e)
def step(f,*a,**k):
    print(f"\n===== {f.__name__} {a}")
    try: return f(*a,**k)
    except Exception: traceback.print_exc()
def wr(p,s,t=None):
    p="\\\\?\\"+p; os.makedirs(os.path.dirname(p),exist_ok=True)
    with open(p,"wb") as f: f.write(s if isinstance(s,bytes) else s.encode())
    if t: os.utime(p,(t,t))
A=r"C:\Users\Anna"
def files(big=0):
    r=random.Random(5)
    for y in range(2019,2027):
        for i in range(12):
            wr(rf"{A}\Documents\Letters\{y}\Letter {i+1:02d}.docx", r.randbytes(2000+i*777), 1546300800+(y-2019)*31536000+i*2600000)
    for i in range(40): wr(rf"{A}\Pictures\Summer 2024\IMG_{i:04d}.jpg", r.randbytes(200000+i*9000), 1719800000+i*600)
    wr(rf"{A}\Pictures\Überraschung für Jörg & Zoë.png", r.randbytes(300000))
    wr(rf"{A}\Pictures\日本 旅行 😀.jpg", r.randbytes(300000))
    wr(rf"{A}\Documents\{'A very long file name that goes on and on '*5}.txt", b"long")
    deep="\\".join(["Folder level %02d with a longish name"%i for i in range(14)])
    wr(rf"{A}\Documents\Deep\{deep}\bottom.txt", b"deep")
    wr(rf"{A}\Documents\Tax & accounts\2025 return.xlsx", r.randbytes(51000))
    wr(rf"{A}\Documents\empty.txt", b"")
    wr(rf"{A}\Videos\Holiday.mp4", r.randbytes(60_000_000))
    for i in range(big): wr(rf"{A}\Documents\Many\file {i:05d}.txt", f"{i}")
DB=r"C:\Users\Anna\My backups.brodalf"
def story(big=0, second=True):
    files(big)
    cli("new",DB,rf"{A}\Documents",rf"{A}\Pictures",rf"{A}\Videos")
    cli("scan",DB,quiet=big>0)
    d=Drive("Blue WD",mb=1500); cli("drive",DB,d.root,"Blue WD","--location","Office shelf")
    cli("backup",DB,d.root,quiet=big>0)
    e=None
    if second:
        e=Drive("Old Seagate",fs="exfat",mb=1300); cli("drive",DB,e.root,"Old Seagate","--location","Parents' house")
        cli("backup",DB,e.root,quiet=big>0); cli("verify",DB,e.root,quiet=big>0); e.unplug()
    wr(rf"{A}\Documents\Letters\2026\Letter 01.docx", b"edited now"*300)
    wr(rf"{A}\Documents\Letters\2026\New letter.docx", b"new"*300)
    os.remove(rf"{A}\Documents\Letters\2019\Letter 03.docx")
    cli("scan",DB,quiet=big>0)
    return d,e
def reg(**k):
    h=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF")
    for n,v in k.items(): winreg.SetValueEx(h,n,0,winreg.REG_SZ if isinstance(v,str) else winreg.REG_DWORD,v)
def dark(on):
    h=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize")
    winreg.SetValueEx(h,"AppsUseLightTheme",0,winreg.REG_DWORD,0 if on else 1)
def scale(rel):
    """steps from the recommended scale: 100,125,150,175,200"""
    r=U.SystemParametersInfoW(0x9F,ctypes.c_int(rel).value & 0xffffffff,None,1); time.sleep(2.5)
    print("scale",rel,"->",r,"dpi",U.GetDpiForSystem(), "mon", mondpi())
def menuid(a,p):
    m=[i for q,i,g in menulist(a) if p in q.replace("&","")]
    if not m: raise RuntimeError("no menu "+p)
    return m[0]
def post(a,p): win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,menuid(a,p),0)
def front(a,h=None):
    h=h or a.win.handle
    try: win32gui.SetForegroundWindow(h)
    except Exception: U.keybd_event(0x12,0,0,0); U.keybd_event(0x12,0,2,0); win32gui.SetForegroundWindow(h)
def click(x,y,right=False):
    win32api.SetCursorPos((x,y)); d,u=(8,16) if right else (2,4); win32api.mouse_event(d,0,0); win32api.mouse_event(u,0,0); time.sleep(.3)
def ctl(a,id,h=None):
    for c in kids(h or a.win.handle):
        if win32gui.GetDlgCtrlID(c)==id: return c
def rect(h): return win32gui.GetWindowRect(h)
def pressb(h,text):
    for c in kids(h):
        if win32gui.GetClassName(c)=="Button" and wtext(c).replace("&","").startswith(text): win32gui.PostMessage(c,0xF5,0,0); time.sleep(.8); return True
    print("  NO BUTTON",text,"in",dtext(h)); return False
def answer(a,text):
    for h in tops(a):
        if any(wtext(c).replace("&","").startswith(text) for c in kids(h)): return pressb(h,text)
    print("  NO DIALOG WITH",text,[dtext(h) for h in tops(a)])
def showtops(a,name):
    for i,h in enumerate(tops(a)): snap(a,f"{name}{i or ''}",h); print(f"<{name}>",dtext(h),"UIA",uiatext(a,h)[:1500] if len(kids(h))<8 else "")
def treepick(a,*path):
    from pywinauto.controls.common_controls import TreeViewWrapper
    tv=TreeViewWrapper(ctl(a,100)); n=[r for r in tv.roots() if path[0] in r.text()][0]
    for p in path[1:]: n.expand(); time.sleep(.4); n=[c for c in n.children() if p in c.text()][0]
    n.select(); time.sleep(.8)
def loglines(a,k=12): return "\n".join(wtext(ctl(a,102)).split("\r\n")[-k:]) if ctl(a,102) else "(log hidden)"
def mondpi():
    m=U.MonitorFromPoint(wintypes.POINT(5,5),1); x=wintypes.UINT();y=wintypes.UINT()
    ctypes.windll.shcore.GetDpiForMonitor(m,0,ctypes.byref(x),ctypes.byref(y)); return x.value
def snap(a,name,w=None):
    from PIL import ImageGrab
    w=w or a.win
    r=win32gui.GetWindowRect(w if isinstance(w,int) else w.handle)
    r=(max(r[0]-2,0),max(r[1]-2,0),min(r[2]+2,1920),min(r[3]+2,1080))
    ImageGrab.grab(bbox=r).save(OUT/f"{name}.png"); print("snap",name,r)
def wtext(h):
    n=win32gui.SendMessage(h,win32con.WM_GETTEXTLENGTH,0,0); b=ctypes.create_unicode_buffer(n+2)
    U.SendMessageW(h,win32con.WM_GETTEXT,n+1,b); return b.value
def kids(h):
    r=[]; win32gui.EnumChildWindows(h,lambda c,_:r.append(c) or True,None); return [c for c in r if win32gui.IsWindowVisible(c)]
def clip(h,label):
    """texts that do not fit their control, and controls that overlap or leave the window"""
    dpi=U.GetDpiForWindow(h); f=win32ui.CreateFont({"name":"Segoe UI","height":-round(12*dpi/96),"weight":400})
    dc=win32ui.CreateDCFromHandle(win32gui.GetDC(0)); dc.SelectObject(f)
    cl=win32gui.GetClientRect(h); o=win32gui.ClientToScreen(h,(0,0)); ks=kids(h); rs=[]
    for c in ks:
        cn=win32gui.GetClassName(c); t=wtext(c); r=win32gui.GetWindowRect(c); w,hh=r[2]-r[0],r[3]-r[1]
        if w<=1 or hh<=1: continue
        st=win32gui.GetWindowLong(c,-16)
        if (r[2]>o[0]+cl[2]+2 or r[3]>o[1]+cl[3]+2) and win32gui.GetParent(c)==h: print(f"  OUT[{label}] {cn} {t[:60]!r} {r}")
        if win32gui.GetParent(c)==h: rs.append((r,cn,t))
        if cn in("Static","Button") and t and (st&0xf)!=7:
            m=dc.GetTextExtent(t.replace("&","").split("\n")[0])
            rc=ctypes.wintypes.RECT(0,0,w,0)
            tt=t; lines=U.DrawTextW(dc.GetSafeHdc(),tt,len(tt),ctypes.byref(rc),0x10|0x400)
            if cn=="Button" and m[0]>w-(18*dpi//96 if (st&0xf) in(2,3,4,5,6,9) else 6*dpi//96): print(f"  CUT[{label}] Button w={w} needs {m[0]} {t!r}")
            if cn=="Static" and rc.bottom>hh+3: print(f"  CUT[{label}] Static {w}x{hh} needs h={rc.bottom} {t[:150]!r}")
    for i in range(len(rs)):
        for j in range(i):
            a,b=rs[i][0],rs[j][0]
            ix=min(a[2],b[2])-max(a[0],b[0]); iy=min(a[3],b[3])-max(a[1],b[1])
            if ix>3 and iy>3 and not("Tab" in rs[i][1] or "Tab" in rs[j][1]): print(f"  OVERLAP[{label}] {rs[i][1]} {rs[i][2][:40]!r} {a} / {rs[j][1]} {rs[j][2][:40]!r} {b}")
def menulist(a):
    r=[]
    def go(m,pre):
        n=win32gui.GetMenuItemCount(m)
        for i in range(n):
            b=ctypes.create_unicode_buffer(300); U.GetMenuStringW(m,i,b,300,0x400)
            s=win32gui.GetSubMenu(m,i); st=U.GetMenuState(m,i,0x400)
            p=pre+b.value
            if s: go(s,p+" > ")
            elif b.value: r.append((p,win32gui.GetMenuItemID(m,i),bool(st&3)))
    go(win32gui.GetMenu(a.win.handle),""); return r
def tops(a):
    r=[]
    def f(h,_):
        _,p=__import__("win32process").GetWindowThreadProcessId(h)
        if p==a.p.pid and win32gui.IsWindowVisible(h) and h!=a.win.handle and win32gui.GetClassName(h) not in("tooltips_class32","IME","MSCTFIME UI"): r.append(h)
        return True
    win32gui.EnumWindows(f,None); return r
def dtext(h):
    s=f"[{win32gui.GetClassName(h)}] {wtext(h)!r}\n"
    for c in kids(h):
        t=wtext(c)
        if t: s+=f"    {win32gui.GetClassName(c)} {'' if win32gui.IsWindowEnabled(c) else '(grey) '}{t!r}\n"
    return s
def uiatext(a,h):
    try:
        from pywinauto import Application
        w=Application(backend="uia").connect(process=a.p.pid).window(handle=h)
        return " | ".join(f"{c.element_info.control_type}:{c.window_text()!r}" for c in w.descendants() if c.window_text())
    except Exception as x: return f"uia {x}"
def closeall(a,n=6):
    for _ in range(n):
        t=tops(a)
        if not t: return True
        h=t[0]
        try: win32gui.SetForegroundWindow(h)
        except Exception: pass
        a.keys("{ESC}"); time.sleep(.3)
        if win32gui.IsWindow(h) and win32gui.IsWindowVisible(h): win32gui.PostMessage(h,win32con.WM_CLOSE,0,0); time.sleep(.4)
    print("  STILL OPEN:",[dtext(h) for h in tops(a)]); return not tops(a)
def cmd(a,id,name,wait=1.0,keep=False,text=True):
    win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,id,0); time.sleep(wait)
    t=tops(a)
    for i,h in enumerate(t):
        n=f"{name}{'-'+str(i) if i else ''}"
        try: snap(a,n,h)
        except Exception as x: print("snap failed",x)
        if text: print(dtext(h)); clip(h,n)
        if win32gui.GetClassName(h)=="#32770" and text and len(kids(h))<=2: print("  UIA:",uiatext(a,h))
    if not t: print("  no window after",name)
    if not keep: closeall(a)
    return t
def size(a,w,h,x=0,y=0):
    win32gui.ShowWindow(a.win.handle,win32con.SW_RESTORE); win32gui.SetWindowPos(a.win.handle,0,x,y,w,h,0x14); time.sleep(.7)
    print("asked",w,h,"got",win32gui.GetWindowRect(a.win.handle))
def tab(a,n): 
    a.win.set_focus(); a.keys("^%d"%n); time.sleep(.8)
def idle(a,t=90):
    """wait until the running-job Stop menu item is grey"""
    e=time.time()+t
    while time.time()<e:
        g=[x for x in menulist(a) if x[0].endswith("Esc")]
        if g and g[0][2]: return True
        time.sleep(.5)
    print("STILL BUSY"); return False
