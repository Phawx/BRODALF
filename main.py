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
d,e=story()
small=Drive("Klein",fs="exfat",mb=600); cli("drive",DB,small.root,"Klein","--location","Schublade")
cli("backup",DB,small.root); cli("verify",DB,d.root,quiet=True)
vic=glob.glob(d.root+"BRODALF/**/Letter 05.docx",recursive=True)
if vic: b=open(vic[0],"r+b"); st=os.stat(vic[0]); b.seek(10); b.write(b"XXXX"); b.close(); os.utime(vic[0],ns=(st.st_atime_ns,st.st_mtime_ns))
cli("verify",DB,d.root,quiet=True)
def burst(a,name,secs=4):
    t=time.time(); k=0; last=None
    while time.time()-t<secs:
        im=grab(a.win.handle).convert("RGB")
        if last is None or ImageChops.difference(im,last).getbbox(): add(name,f"{time.time()-t:.2f}",im.resize((im.width//2,im.height//2))); last=im
        k+=1
    print("burst",name,k,"looks",len(SHEET.get(name,[])),"different")
def paint():
    reg(Language="en",Appearance=1,LastTab=0,LogOpen=1); a=App(DB,wait=.5); burst(a,"open",6); idle(a); stale(a,"opened"); closeall(a)
    size(a,1240,840); stale(a,"sized"); 
    for i in range(3):
        a.keys("{F5}"); burst(a,f"scan{i}",3); idle(a); closeall(a); stale(a,f"scan{i}")
    for w,h in ((1000,900),(1500,900),(1240,760),(1600,1000),(900,800)):
        size(a,w,h); stale(a,f"size{w}")
    # log shown and hidden
    for i in range(2):
        U.SendMessageW(a.win.handle,0x111,win32gui.GetDlgCtrlID([c for c in kids(a.win.handle) if "the log" in wtext(c)][0]),[c for c in kids(a.win.handle) if "the log" in wtext(c)][0]); burst(a,f"log{i}",1); stale(a,f"log{i}")
    for n in range(1,7): tab(a,n); stale(a,f"tab{n}")
    # drag the bottom edge
    r=win32gui.GetWindowRect(a.win.handle); win32api.SetCursorPos((r[0]+300,r[3]-3)); win32api.mouse_event(2,0,0)
    for i in range(12): win32api.SetCursorPos((r[0]+300,r[3]-3-i*12)); add("drag",str(i),grab(a.win.handle).resize((600,400))); time.sleep(.03)
    win32api.mouse_event(4,0,0); stale(a,"dragged"); a.close()
def keyboard():
    reg(Language="en",Appearance=1,LastTab=0,LogOpen=1); a=App(DB,wait=4); idle(a); closeall(a); size(a,1300,900); a.win.set_focus()
    seen=[]
    import win32process
    me=win32api.GetCurrentThreadId(); t,_=win32process.GetWindowThreadProcessId(a.win.handle); win32process.AttachThreadInput(me,t,True)
    for i in range(45):
        a.keys("{TAB}"); f=win32gui.GetFocus(); seen.append(f"{win32gui.GetDlgCtrlID(f)}:{wtext(f)[:30]!r}" if f else "none")
        if i<30: add("keys",str(i),grab(a.win.handle).resize((650,450)))
    print("TAB ORDER"); print("\n".join(seen)); a.close()
def one(tag,lang,theme,w,h,dialogs=True):
    reg(Language=lang,Appearance=theme,LastTab=0); a=App(DB,wait=5); idle(a); time.sleep(1); closeall(a)
    size(a,w,h); tabs(a,tag); 
    if dialogs: tab(a,1); dlgs(a,tag)
    a.close(); time.sleep(1); sheets()
step(res,1366,768)
step(one,"de768","de",2,1366,768); step(one,"es768min","es",1,100,100,False)
step(scale,1); step(one,"de768x125","de",1,1366,768)
step(scale,2); step(one,"es768x150","es",2,1366,768)
step(res,1920,1080)
step(one,"de150","de",2,100,100); step(scale,4); step(one,"es175","es",1,1920,1040); step(one,"de175","de",2,100,100)
step(scale,1); step(one,"en125","en",2,1400,900)
