from common import *
P="correct horse 1"; E2={"BRODALF_PASSPHRASE":P,"BRODALF_NEW_PASSPHRASE":P}
d,e=story(3000,second=False)
print(cli("help")[1][-6000:] if False else "")
a=App(DB,wait=5); idle(a); closeall(a); size(a,1500,960,40,20)
def ed(h,id): return [c for c in kids(h) if win32gui.GetDlgCtrlID(c)==id][0]
def ok(h): win32gui.PostMessage(ed(h,1),0xF5,0,0); time.sleep(1.5)
def st(h,id,t): U.SendMessageW(ed(h,id),0xC,0,t); time.sleep(.3)
def prep():
    front(a); a.keys("^5"); pressb(a.win.handle,"Set a passphrase"); h=tops(a)[0]; st(h,1011,P); st(h,1012,P); pressb(h,"Also encrypt"); ok(h); time.sleep(3); showtops(a,"a1"); closeall(a); time.sleep(1); showtops(a,"a1b"); closeall(a)
    a.keys("^1"); treepick(a,"Documents","Tax"); pressb(a.win.handle,"Encrypt it"); answer(a,"Encrypt"); time.sleep(1); closeall(a)
    treepick(a,"Pictures","Summer"); pressb(a.win.handle,"Star it"); time.sleep(.5); closeall(a); idle(a)
step(prep)
def lockscan():
    front(a); a.keys("^5"); pressb(a.win.handle,"Don't keep the passphrase"); time.sleep(1); showtops(a,"b1-forgot"); closeall(a); snap(a,"b2-tab")
    wr(rf"{A}\Documents\new after lock.txt",b"x"*5000); front(a); a.keys("{F5}")
    for i in range(6): time.sleep(1.5); print("t",i,"tops",[wtext(h) for h in tops(a)]); showtops(a,f"b3-{i}"); a.shot(f"b3-{i}-screen") if i in(0,3) else None
    if tops(a): a.keys("{ESC}"); time.sleep(2); showtops(a,"b4-after-cancel"); a.shot("b4-screen"); 
    for k in range(3):
        if tops(a): a.keys("{ESC}"); time.sleep(1.5); showtops(a,f"b5-{k}")
    snap(a,"b6-main"); print(loglines(a,12)); print("STOP menu grey?",[g for p,i,g in menulist(a) if p.endswith("Esc")])
    win32gui.PostMessage(a.win.handle,win32con.WM_CLOSE,0,0); time.sleep(2); showtops(a,"b7-close"); a.shot("b7-screen")
    for h in tops(a):
        c=[c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1011]
        if c: st(h,1011,P); ok(h); time.sleep(3)
    print("alive",a.alive()); 
    if a.alive(): showtops(a,"b8"); closeall(a); a.close()
step(lockscan)
cli("status",DB,env=E2)
def blank():
    for i in range(12): wr(rf"{A}\Videos\Film {i:02d}.mp4", random.randbytes(60_000_000))
    reg(LastTab=0)
    b=App(DB,wait=3); h=tops(b)[0]; st(h,1011,P); ok(h); time.sleep(1)
    import win32process
    m=[]; win32gui.EnumWindows(lambda w,_: m.append(w) if win32gui.GetClassName(w)=="BrodalfMain" and win32process.GetWindowThreadProcessId(w)[1]==b.p.pid else None or True,None)
    b.win=b.app.window(handle=m[0]).wrapper_object(); idle(b); closeall(b); size(b,1500,960,40,20)
    # keyboard: what Tab reaches
    b.keys("^1"); names=[]
    class G(ctypes.Structure): _fields_=[("cb",wintypes.DWORD),("fl",wintypes.DWORD),("act",wintypes.HWND),("foc",wintypes.HWND),("c",wintypes.HWND),("m",wintypes.HWND),("mv",wintypes.HWND),("car",wintypes.HWND),("r",wintypes.RECT)]
    for i in range(24):
        b.keys("{TAB}"); g=G(cb=ctypes.sizeof(G)); U.GetGUIThreadInfo(U.GetWindowThreadProcessId(b.win.handle,None),ctypes.byref(g)); names.append((win32gui.GetClassName(g.foc),wtext(g.foc)[:25]) if g.foc else None)
    print("TAB ORDER",names); print("visible buttons",[wtext(c) for c in kids(b.win.handle) if win32gui.GetClassName(c)=="Button" and win32gui.IsWindowEnabled(c)])
    post(b,"Back up to every plugged-in drive"); time.sleep(1.2); showtops(b,"c0")
    for n in (4,5,2): front(b); b.keys(f"^{n}"); time.sleep(.3); snap(b,f"c1-tab{n}")
    front(b); b.keys("^1"); names=[]
    for i in range(16):
        b.keys("{TAB}"); g=G(cb=ctypes.sizeof(G)); U.GetGUIThreadInfo(U.GetWindowThreadProcessId(b.win.handle,None),ctypes.byref(g)); names.append((win32gui.GetClassName(g.foc),wtext(g.foc)[:25]) if g.foc else None)
    print("TAB ORDER IN JOB",names); snap(b,"c2")
    idle(b,120); time.sleep(1); closeall(b); front(b); b.keys("^4"); time.sleep(.6); snap(b,"c3-tab4"); snap(b,"c3")
    b.keys("^1"); treepick(b,"Documents","Deep",*["Folder level %02d"%i for i in range(14)]); l=ctl(b,129); lr=rect(l); click(lr[0]+60,lr[1]+40); click(lr[0]+60,lr[1]+40,True); b.keys("{DOWN}{ENTER}"); time.sleep(6); b.shot("c4-explorer")
    b.close()
step(blank)
def smallset():
    # 175%: can Settings' OK be reached with the mouse?
    scale(3); reg(LastTab=0); b=App(DB,wait=3); h=tops(b)[0]; st(h,1011,P); ok(h); time.sleep(3); 
    import win32process
    m=[]; win32gui.EnumWindows(lambda w,_: m.append(w) if win32gui.GetClassName(w)=="BrodalfMain" and win32process.GetWindowThreadProcessId(w)[1]==b.p.pid else None or True,None)
    b.win=b.app.window(handle=m[0]).wrapper_object(); idle(b); closeall(b)
    for id,n in ((707,"set"),(703,"risk"),(717,"del"),(787,"legend")):
        win32gui.PostMessage(b.win.handle,0x111,id,0); time.sleep(1.2); h=tops(b)[0]; mi=win32api.GetMonitorInfo(win32api.MonitorFromWindow(h)); print(n,"dialog",rect(h),"work",mi["Work"],"style sizable",bool(win32gui.GetWindowLong(h,-16)&0x40000))
        for c in kids(h):
            if win32gui.GetDlgCtrlID(c) in(1,2): print("   ",wtext(c),rect(c))
        b.shot("d-"+n); closeall(b)
    b.close(); scale(0)
step(smallset)
