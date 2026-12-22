from common import *
d,e=story(25000,second=False)
import threading
a=App(DB,wait=2)
def ping(ms=5000):
    r=ctypes.c_ulong(); t=time.time(); ok=U.SendMessageTimeoutW(a.win.handle,0,0,0,2,ms,ctypes.byref(r)); return (time.time()-t)*1000 if ok else None
def watch(secs,label):
    w=[];t=time.time()
    while time.time()-t<secs:
        w.append(ping() or 5000); time.sleep(.02)
    print(f"RESP[{label}] max {max(w):.0f} ms, over100: {sum(x>100 for x in w)} of {len(w)}")
def start():
    t=time.time(); watch(5,"opening"); idle(a); print("idle after",time.time()-t); snap(a,"b0")
    for h in tops(a): print("START",dtext(h),uiatext(a,h))
    closeall(a)
step(start); size(a,1500,960,40,20)
def lst():
    return max([c for c in kids(a.win.handle) if win32gui.GetClassName(c)=="SysListView32"],key=lambda h:U.SendMessageW(h,0x1004,0,0))
def many():
    tab(a,1); print(a.texts())
    ed=[c for c in kids(a.win.handle) if win32gui.GetClassName(c)=="Edit"]
    print("edits",[(wtext(c)) for c in ed])
    U.SendMessageW(ed[0],0xC,0,"file 1"); t=time.time(); time.sleep(.2); watch(4,"search"); snap(a,"b1-search")
    U.SendMessageW(ed[0],0xC,0,"file 24999"); time.sleep(2); snap(a,"b2-search")
    U.SendMessageW(ed[0],0xC,0,"zzz no such"); time.sleep(2); snap(a,"b2b-search")
    U.SendMessageW(ed[0],0xC,0,""); time.sleep(1.5)
    tr=[c for c in kids(a.win.handle) if win32gui.GetClassName(c)=="SysTreeView32"][0]
    U.SetForegroundWindow(a.win.handle)
    from pywinauto.controls.common_controls import TreeViewWrapper
    tv=TreeViewWrapper(tr); print("roots",[r.text() for r in tv.roots()])
    r0=tv.roots()[0]; r0.expand(); time.sleep(1); ch=r0.children(); print([c.text() for c in ch])
    m=[c for c in ch if "Many" in c.text()][0]; t=time.time(); m.select(); print("select took",time.time()-t); watch(4,"folder of 25000"); snap(a,"b3-many")
    l=lst(); print("rows",U.SendMessageW(l,0x1004,0,0))
    U.SetFocus(l); a.keys("{END}"); 
    lr=win32gui.GetWindowRect(l); win32api.SetCursorPos((lr[0]+60,lr[1]+60)); win32api.mouse_event(2,0,0); win32api.mouse_event(4,0,0); time.sleep(.5)
    t=time.time(); a.keys("{END}"); time.sleep(.5); snap(a,"b4-end"); print("end",time.time()-t)
    t=time.time(); a.keys("^a"); watch(3,"select all"); snap(a,"b5-selall"); print("ctrl a",time.time()-t)
    # sort by each header
    for x in (60,300,420,560,700):
        win32api.SetCursorPos((lr[0]+x,lr[1]+10)); win32api.mouse_event(2,0,0); win32api.mouse_event(4,0,0); watch(1.5,f"sort {x}")
    snap(a,"b6-sort")
step(many)
def nextb():
    for n in (2,3,4,5,6,1): 
        t=time.time(); win32gui.SetForegroundWindow(a.win.handle); a.keys(f"^{n}"); print("tab",n,f"{(time.time()-t):.2f}s"); watch(1.5,f"tab {n}"); snap(a,f"b7-tab{n}")
step(nextb)
def lists():
    for p,id,g in menulist(a):
        l=p.replace("&","")
        if any(k in l for k in("Largest","Files at risk, and","Deleted files...","Older versions","Status of every")) and "View" in l:
            t=time.time(); win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,id,0)
            while not tops(a) and time.time()-t<20: time.sleep(.05)
            print("LIST",l,f"{time.time()-t:.2f}s"); time.sleep(.5); [snap(a,"b8-"+l.split("> ")[1][:12].strip(". ,"),h) for h in tops(a)]; closeall(a)
step(lists)
def mid(p): return [i for q,i,g in menulist(a) if p in q.replace("&","")][0]
def jobs():
    for i in range(8): wr(rf"{A}\Videos\Film {i}.mp4", random.randbytes(60_000_000))
    f=Drive("Second",mb=2000); time.sleep(3); 
    print("tops after plug of new drive",[dtext(h) for h in tops(a)]); 
    for h in tops(a): snap(a,"c0-newdrive",h)
    closeall(a)
    cli("drive",DB,f.root,"Second")
    win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,mid("Refresh"),0); time.sleep(3); idle(a)
    win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,mid("Scan now"),0); watch(3,"scan"); snap(a,"c1-scan"); idle(a); snap(a,"c2-scanned")
    for h in tops(a): print("AFTER SCAN",dtext(h),uiatext(a,h)); snap(a,"c2-dlg",h)
    closeall(a)
    win32gui.PostMessage(a.win.handle,win32con.WM_COMMAND,mid("Back up to every plugged-in drive"),0); watch(4,"backup"); snap(a,"c3-backup")
    for h in tops(a): print("AT BACKUP",dtext(h),uiatext(a,h)); snap(a,"c3-dlg",h)
    for n in range(1,7): a.win.set_focus(); a.keys(f"^{n}"); watch(1,f"backup tab{n}"); snap(a,f"c4-tab{n}")
    print("greyed during job:"); print("\n".join(f"{p} grey={g}" for p,i,g in menulist(a)))
    cmd(a,mid("Settings..."),"c5-settings-during")
    a.keys("^1"); 
    # close during job
    win32gui.PostMessage(a.win.handle,win32con.WM_CLOSE,0,0); time.sleep(1.5); a.shot("c6-close")
    for h in tops(a): print("CLOSE Q",dtext(h),uiatext(a,h))
    a.keys("{ESC}"); time.sleep(1); print("after esc alive",a.alive(),"tops",tops(a)); snap(a,"c7")
    idle(a,300)
    for h in tops(a): print("AFTER BACKUP",dtext(h),uiatext(a,h)); snap(a,"c8-dlg",h)
    snap(a,"c8"); print(a.texts()); closeall(a)
    # check and close for real
    from pywinauto import Application
    cmd(a,mid("Check a drive"),"c9-check",keep=True); print("menus?"); a.keys("{DOWN}{ENTER}"); time.sleep(1.5)
    for h in tops(a): print("CHECK Q",dtext(h),uiatext(a,h)); snap(a,"c10",h)
    a.keys("{ENTER}"); time.sleep(1.5); snap(a,"c11")
    win32gui.PostMessage(a.win.handle,win32con.WM_CLOSE,0,0); time.sleep(1.2); a.shot("c12-close")
    for h in tops(a): print("CLOSE Q2",dtext(h),uiatext(a,h))
    a.keys("{LEFT}{ENTER}"); t=time.time()
    while a.alive() and time.time()-t<30: time.sleep(.1)
    print("closed",not a.alive(),time.time()-t)
step(jobs)
cli("status",DB,quiet=False)
if a.alive(): a.close()
