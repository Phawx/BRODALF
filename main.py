from common import *
d,e=story(25000,second=False)
f=Drive("Second",mb=2000); cli("drive",DB,f.root,"Second"); 
a=App(DB,wait=4); idle(a); time.sleep(1); showtops(a,"start"); closeall(a)
size(a,1500,960,40,20)
def ping():
    r=ctypes.c_ulong(); t=time.perf_counter(); ok=U.SendMessageTimeoutW(a.win.handle,0,0,0,2,20000,ctypes.byref(r)); x=(time.perf_counter()-t)*1000; return x if ok else 99999.
def watch(secs,label):
    w=[];t=time.time()
    while time.time()-t<secs: w.append(ping()); time.sleep(.02)
    print(f"RESP[{label}] max {max(w):.0f} ms, over 100 ms: {sum(x>100 for x in w)} of {len(w)}")
def lst():
    treepick(a,"Documents","Many"); snap(a,"b1-many"); l=ctl(a,129); lr=rect(l); print("rows",U.SendMessageW(l,0x1004,0,0))
    front(a); click(lr[0]+60,lr[1]+60); U.SetForegroundWindow(a.win.handle); a.keys("{END}"); watch(1,"end"); snap(a,"b2-end")
    a.keys("^a"); watch(1,"ctrl a"); snap(a,"b3-ctrla")
    for x in (560-333,760-333,860-333,1100-333-20,60): click(lr[0]+x,lr[1]+12); watch(1.5,f"sort {x}")
    snap(a,"b4-sort"); a.keys("{BACKSPACE}"); time.sleep(.6); snap(a,"b5-backspace")
step(lst)
def search():
    s=ctl(a,114); front(a); a.keys("^f"); 
    for t in ("file 1","file 24999","zzz none","anna","über","日本","long file name"):
        a.keys("^a"); U.SendMessageW(s,0xC,0,t); watch(2,"search "+t); print(t,"rows",[(win32gui.GetDlgCtrlID(c),U.SendMessageW(c,0x1004,0,0)) for c in kids(a.win.handle) if win32gui.GetClassName(c)=="SysListView32"]); snap(a,"b6-"+t.encode("ascii","replace").decode().replace("?","u").replace(" ","_"))
    a.keys("{ESC}"); time.sleep(.5); snap(a,"b7-esc"); U.SendMessageW(s,0xC,0,"")
step(search)
def files_details():
    treepick(a,"Documents","Letters","2026"); l=ctl(a,129); lr=rect(l); click(lr[0]+60,lr[1]+40); snap(a,"b8-file"); click(lr[0]+60,lr[1]+40,True); time.sleep(.5); a.shot("b8-ctx"); a.keys("{ESC}{ESC}")
    treepick(a,"Documents"); lr=rect(l); click(lr[0]+60,lr[1]+30+26*4+10); snap(a,"b9-long"); time.sleep(1.2); a.shot("b9-longtip")
    treepick(a,"Documents","Deep",*["Folder level %02d"%i for i in range(14)]); snap(a,"b9-deep"); print("address",wtext(ctl(a,130))); lr=rect(l); click(lr[0]+60,lr[1]+40); snap(a,"b9-deepfile"); click(lr[0]+60,lr[1]+40,True); a.keys("{DOWN}{ENTER}"); time.sleep(3); a.shot("b9-deep-explorer"); showtops(a,"b9-deep-dlg"); closeall(a)
    ps("(New-Object -ComObject Shell.Application).Windows() | % { $_.Quit() }")
step(files_details)
def local():
    front(a); a.keys("^3"); time.sleep(.8); snap(a,"c0-local-a"); l=[c for c in kids(a.win.handle) if win32gui.GetClassName(c)=="SysListView32"][0]; lr=rect(l)
    for i in (60,130,60): click(lr[0]+100,lr[1]+i); time.sleep(.4); snap(a,f"c0-local-{i}")
    size(a,1500,900,40,20); snap(a,"c0-local-b"); size(a,1500,960,40,20)
step(local)
def jobs():
    for i in range(12): wr(rf"{A}\Videos\Film {i:02d}.mp4", random.randbytes(70_000_000))
    front(a); a.keys("^1"); post(a,"Scan the backup"); watch(1.5,"scan"); snap(a,"c1-scan"); idle(a); showtops(a,"c1-after"); closeall(a)
    a.keys("^3"); time.sleep(.5); post(a,"Back up to every plugged-in drive"); time.sleep(1); showtops(a,"c2-dlg"); watch(2,"backup"); snap(a,"c2-backup")
    print("menus during a job:"); print("\n".join(f"{p} grey={g}" for p,i,g in menulist(a)))
    for n in range(1,7): front(a); a.keys(f"^{n}"); watch(.5,f"backup tab{n}"); snap(a,f"c3-tab{n}")
    win32gui.PostMessage(a.win.handle,win32con.WM_CLOSE,0,0); time.sleep(1); a.shot("c4-close"); showtops(a,"c4-closeq"); a.keys("{ESC}"); time.sleep(.5); print("alive",a.alive(),"tops",len(tops(a)))
    a.keys("{TAB}{TAB}"); front(a); a.keys("{ESC}"); time.sleep(1.5); showtops(a,"c5-esc-stop"); snap(a,"c5-esc"); closeall(a); idle(a,200); snap(a,"c6-done"); showtops(a,"c6-done-dlg"); closeall(a); print(loglines(a,20))
    post(a,"Back up to every plugged-in drive"); time.sleep(1); closeall(a) if tops(a) else None
    idle(a,300); time.sleep(1); snap(a,"c7-done2"); showtops(a,"c7-dlg"); closeall(a); print(loglines(a,20))
    front(a); a.keys("^3"); time.sleep(.6); snap(a,"c8-local-full")
    post(a,"Check a drive"); time.sleep(.7); a.shot("c9-checkmenu"); a.keys("{DOWN}{ENTER}"); time.sleep(1); showtops(a,"c9-check"); a.keys("{ENTER}"); time.sleep(1); snap(a,"c10-checking")
    win32gui.PostMessage(a.win.handle,win32con.WM_CLOSE,0,0); time.sleep(.8); showtops(a,"c11-closeq"); answer(a,"Stop and close"); t=time.time()
    while a.alive() and time.time()-t<30: time.sleep(.05)
    print("closed",not a.alive(),f"{time.time()-t:.1f}s")
step(jobs)
if a.alive(): a.close()
cli("status",DB)
b=App(DB,wait=6); snap(b,"d0-reopened"); showtops(b,"d0-dlg"); print(loglines(b,20)); closeall(b); b.close()
