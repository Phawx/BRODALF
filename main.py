from common import *
import glob
from PIL import Image, ImageGrab, ImageChops, ImageDraw
IDS=[716,718,703,723,724,717,725,719,726,715,702,732,707,787,788,714,727,722,762,705,759,729]
SHEET={}
def grab(h):
    r=win32gui.GetWindowRect(h); W=U.GetSystemMetrics(0); H=U.GetSystemMetrics(1)
    return ImageGrab.grab(bbox=(max(r[0],0),max(r[1],0),min(r[2],W),min(r[3],H)))
def add(sheet,name,im): SHEET.setdefault(sheet,[]).append((name,im))
def sheets():
    for s,l in SHEET.items():
        # rows of pictures, at 60 %
        ims=[(n,i.convert("RGB")) for n,i in l]; k=0; part=0
        while k<len(ims):
            x=y=rowh=0; W=2000; cv=Image.new("RGB",(W,2000),(255,0,255)); d=ImageDraw.Draw(cv)
            while k<len(ims):
                n,i=ims[k]
                if x+i.width>W: x=0; y+=rowh+18; rowh=0
                if y+i.height+16>2000 and (x or y): break
                d.text((x+2,y+2),n,fill=(255,255,255)); cv.paste(i,(x,y+16)); x+=i.width+6; rowh=max(rowh,i.height+16); k+=1
            cv.crop((0,0,W,min(2000,y+rowh))).save(OUT/f"sheet-{s}-{part}.png"); part+=1
    SHEET.clear()
def workarea():
    r=wintypes.RECT(); U.SystemParametersInfoW(0x30,0,ctypes.byref(r),0); return (r.left,r.top,r.right,r.bottom)
def outside(h,label):
    wa=workarea(); r=win32gui.GetWindowRect(h)
    if r[0]<wa[0]-8 or r[1]<wa[1] or r[2]>wa[2]+8 or r[3]>wa[3]+8: print(f"  OFFSCREEN[{label}] {r} work {wa}")
def dlgs(a,tag,ids=IDS):
    for i in ids:
        win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,i,0); time.sleep(1.0)
        for k,h in enumerate(tops(a)):
            t=wtext(h); n=f"{tag}-{i}{'-'+str(k) if k else ''}"
            outside(h,f"{n} {t}"); clip(h,f"{n} {t}"); add(tag,f"{n} {t}",grab(h))
        closeall(a); idle(a,20)
def tabs(a,tag):
    for n in range(1,7): tab(a,n); clip(a.win.handle,f"{tag}-t{n}"); add(tag+"-tabs",f"{tag}-t{n}",grab(a.win.handle))
def stale(a,label):
    """what is on the screen against the same painted afresh"""
    h=a.win.handle; win32api.SetCursorPos((5,5)); time.sleep(.6); x=grab(h).convert("RGB")
    U.RedrawWindow(h,None,None,0x1|0x4|0x80|0x400); time.sleep(.6); y=grab(h).convert("RGB")
    if x.size!=y.size: print("  size changed",label); return
    d=ImageChops.difference(x,y).convert("L").point(lambda v:255 if v>24 else 0); bb=d.getbbox()
    n=sum(d.histogram()[1:]) if bb else 0
    print(f"  stale[{label}] {n} px {bb}")
    if n>60: x.save(OUT/f"stale-{label}-was.png"); y.save(OUT/f"stale-{label}-fresh.png")
def res(w,h):
    m=win32api.EnumDisplaySettings(None,-1); m.PelsWidth=w; m.PelsHeight=h; m.Fields=0x80000|0x100000
    print("resolution",w,h,"->",win32api.ChangeDisplaySettings(m,0)); time.sleep(3); print("work",workarea())

from ctypes import wintypes as W
class G(ctypes.Structure): _fields_=[("cb",W.DWORD),("fl",W.DWORD),("act",W.HWND),("foc",W.HWND),("c",W.HWND),("m",W.HWND),("mv",W.HWND),("car",W.HWND),("r",W.RECT)]
def focus(a):
    g=G(cb=ctypes.sizeof(G)); U.GetGUIThreadInfo(U.GetWindowThreadProcessId(a.win.handle,None),ctypes.byref(g)); return f"{win32gui.GetDlgCtrlID(g.foc)}:{wtext(g.foc)[:26]!r}" if g.foc else None
def burst(a,name,secs=4,act=None):
    t=time.time(); k=0; last=None; first=grab(a.win.handle).convert("RGB")
    if act: act()
    while time.time()-t<secs:
        im=grab(a.win.handle).convert("RGB")
        if last is None or ImageChops.difference(im,last).getbbox(): add(name,f"{time.time()-t:.3f}",im.resize((im.width//2,im.height//2))); last=im
        k+=1
    print("burst",name,k,"looks",len(SHEET.get(name,[])),"different")
def redraw_ms(a):
    t=time.perf_counter()
    for i in range(10): U.RedrawWindow(a.win.handle,None,None,0x1|0x4|0x80|0x400|0x100)
    print("  whole redraw",round((time.perf_counter()-t)*100,1),"ms")
def cmdpost(a,i): win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,i,0)
def btn(a,text):
    b=[c for c in kids(a.win.handle) if wtext(c).replace("&","").startswith(text)][0]; return win32gui.GetDlgCtrlID(b),b
def paint():
    for theme in (1,2):
        reg(Language="en",Appearance=theme,LastTab=0,LogOpen=1); a=App(DB,wait=4); idle(a); closeall(a); size(a,1240,840); front(a); redraw_ms(a)
        for i in range(2): burst(a,f"scan{theme}{i}",2.5,lambda:cmdpost(a,701 if False else menuid(a,"Scan"))); idle(a); stale(a,f"scan{theme}{i}")
        for i in range(2):
            idc,b=btn(a,"Hide the log" if i==0 else "Show the log"); burst(a,f"log{theme}{i}",1,lambda:win32gui.PostMessage(b,0xF5,0,0)); stale(a,f"log{theme}{i}")
        for n in (2,3,4,5,6,1): burst(a,f"tab{theme}",.6,lambda:a.keys(f"^{n}")); stale(a,f"tab{theme}{n}")
        a.close(); sheets()
def busy():
    p=A+"\\Documents\\Many"
    for i in range(25000): wr(rf"{A}\Documents\Many\file {i:05d}.txt", f"{i}")
    r=random.Random(3)
    for i in range(12): wr(rf"{A}\Videos\big{i}.mp4", r.randbytes(70_000_000))
    reg(Language="en",Appearance=1,LastTab=0,LogOpen=0); a=App(DB,wait=3); size(a,1240,840); idle(a,200); closeall(a); time.sleep(1); closeall(a); front(a); snap(a,"many")
    a.keys("^1"); print("ORDER",[ (a.keys("{TAB}"),focus(a))[1] for i in range(24)])
    cmdpost(a,125) if False else win32gui.PostMessage(btn(a,"Back up to")[1],0xF5,0,0); time.sleep(1.5); showtops(a,"bk")
    for h in tops(a): print(dtext(h))
    t0=time.time(); n=0
    front(a)
    for t in (2,3,4,5,6,1): a.keys(f"^{t}"); time.sleep(.4); snap(a,f"busy-tab{t}")
    print("IN JOB",[ (a.keys("{TAB}"),focus(a))[1] for i in range(16)])
    while time.time()-t0<150:
        g=[x for x in menulist(a) if x[0].endswith("Esc")]
        if g and g[0][2]: break
        add("job",f"{time.time()-t0:.0f}",grab(a.win.handle)) if n%3==0 else None; n+=1; time.sleep(1)
    print("job took",time.time()-t0); time.sleep(1); snap(a,"after"); print(loglines(a)); closeall(a)
    for t in (3,5): a.keys(f"^{t}"); time.sleep(.6); snap(a,f"after-tab{t}")
    a.close(); sheets()
def deep():
    reg(Language="en",Appearance=1,LastTab=0); b=App(DB,wait=4); idle(b,100); closeall(b); size(b,1240,840); front(b); b.keys("^1")
    treepick(b,"Documents","Deep",*["Folder level %02d"%i for i in range(14)]); snap(b,"deep"); l=ctl(b,129); lr=rect(l); click(lr[0]+60,lr[1]+40); time.sleep(.5); click(lr[0]+60,lr[1]+40,True); b.keys("{DOWN}{ENTER}"); time.sleep(5); b.shot("deep-explorer"); showtops(b,"deepmsg"); closeall(b); b.close()
def full():
    cli("option",DB,"reserve_mb","2GB"); cli("option",DB,"copies","3") if False else None
    for lang in ("en","de"):
        reg(Language=lang,Appearance=1,LastTab=0); wr(rf"{A}\Documents\again {lang}.txt","x"); a=App(DB,wait=4); idle(a,100); closeall(a); size(a,1240,900); front(a)
        for h in kids(a.win.handle):
            if win32gui.GetDlgCtrlID(h)==160: win32gui.PostMessage(h,0xF5,0,0)
        time.sleep(.5); snap(a,f"full-{lang}"); front(a); a.keys("^2"); time.sleep(.5); snap(a,f"full-{lang}-next"); a.close()
    cli("option",DB,"reserve_mb","512MB")
def live():
    reg(Language="en",Appearance=1,LastTab=0); a=App(DB,wait=5); size(a,1100,840); scale(3); closeall(a); cmd(a,765,"to-dark",keep=True); time.sleep(1); a.shot("live-dark"); cmd(a,707,"set-live",keep=True); time.sleep(1); a.shot("live-set175"); scale(0); time.sleep(1); a.shot("live-set100"); closeall(a); stale(a,"live"); a.close()
d,e=story()
small=Drive("Klein",fs="exfat",mb=600); cli("drive",DB,small.root,"Klein","--location","Schublade")

def more(tag,lang,theme,w,h):
    reg(Language=lang,Appearance=theme,LastTab=0); a=App(DB,wait=5); idle(a); time.sleep(1); closeall(a); size(a,w,h); front(a)
    def pressid(i,wait=1.0):
        for c in kids(a.win.handle):
            if win32gui.GetDlgCtrlID(c)==i: win32gui.PostMessage(c,0xF5,0,0); time.sleep(wait); return
        print("no control",i)
    def look(n):
        for k,x in enumerate(tops(a)): outside(x,n); clip(x,f"{tag}-{n}{k}"); add(tag,f"{tag}-{n}{k} {wtext(x)}",grab(x))
    a.keys("^1"); time.sleep(.4); pressid(205); look("skip"); closeall(a)
    a.keys("^5"); time.sleep(.6)
    for c in kids(a.win.handle):
        if win32gui.IsWindowEnabled(c) and win32gui.GetClassName(c)=="Button" and any(x in wtext(c) for x in ("passphrase...","Passphrase festlegen","Establecer una frase")): win32gui.PostMessage(c,0xF5,0,0); time.sleep(1); break
    look("pass"); closeall(a)
    from pywinauto.controls.common_controls import ListViewWrapper
    a.keys("^3"); time.sleep(.6)
    lv=[c for c in kids(a.win.handle) if win32gui.GetClassName(c)=="SysListView32"][0]; lr=rect(lv); click(lr[0]+90,lr[1]+80); click(lr[0]+90,lr[1]+80); time.sleep(1.2); look("drive"); closeall(a)
    a.keys("^1"); time.sleep(.4); add(tag,f"{tag}-files",grab(a.win.handle)); a.keys("^3"); time.sleep(.4); add(tag,f"{tag}-local",grab(a.win.handle))
    cmdpost(a,707); time.sleep(1); look("set"); 
    for x in tops(a): win32gui.SetForegroundWindow(x); a.keys("+{TAB}+{TAB}+{TAB}"); add(tag,f"{tag}-set-end",grab(x))
    closeall(a); cmdpost(a,703); time.sleep(1); look("risk"); closeall(a); cmdpost(a,787); time.sleep(1); look("legend"); closeall(a); a.close(); sheets()

def wheel(h,n):
    r=win32gui.GetWindowRect(h); win32gui.SendMessage(h,0x20A,((-120*n)&0xFFFF)<<16,((r[1]+200)<<16)|(r[0]+200)); time.sleep(.5)
def setdlg(tag,lang,theme,w,h):
    reg(Language=lang,Appearance=theme,LastTab=0); a=App(DB,wait=5); idle(a); time.sleep(1); closeall(a); size(a,w,h); front(a)
    def look(n):
        for k,x in enumerate(tops(a)): outside(x,n); clip(x,f"{tag}-{n}{k}"); add(tag,f"{tag}-{n}{k} {wtext(x)}",grab(x))
    cmdpost(a,707); time.sleep(1.2); look("set")
    for n in (1,2,9): [wheel(x,n) for x in tops(a)]; look(f"wheel{n}")
    for x in tops(a): wheel(x,-20)
    look("back"); closeall(a)
    def pick(path):
        time.sleep(2); 
        for x in tops(a): print("picker",wtext(x)); win32gui.SetForegroundWindow(x)
        from pywinauto.keyboard import send_keys
        send_keys(path,with_spaces=True); time.sleep(.5); send_keys("{ENTER}"); time.sleep(2)
        if any("#32770"==win32gui.GetClassName(x) and win32gui.GetDlgItem(x,1) and [c for c in kids(x) if win32gui.GetClassName(c).startswith("DUIView")] for x in tops(a)): send_keys("{ENTER}"); time.sleep(2)
    os.makedirs(r"C:\Users\Anna\Dropbox",exist_ok=True); os.makedirs(r"C:\Users\Anna\Stick",exist_ok=True)
    a.keys("^4"); time.sleep(.5)
    for i,p,n in ((menuid(a,"Add an extra"),r"C:\Users\Anna\Dropbox","place"),(menuid(a,"Set up an external"),r"C:\Users\Anna\Stick","label")) if lang=="en" else ():
        print("id",i,n); front(a); cmdpost(a,i); pick(p); look(n)
        for x in tops(a): wheel(x,9)
        look(n+"-end"); closeall(a); time.sleep(1); closeall(a)
    a.close(); sheets()
step(paint); step(scale,4); step(setdlg,"de175","de",2,1920,1040); step(setdlg,"es175","es",1,1920,1040); step(setdlg,"en175","en",1,1920,1040); step(live)
step(scale,0); step(res,1366,768); step(scale,1); step(setdlg,"en768x125","en",1,1366,768)
