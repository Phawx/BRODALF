from common import *
import glob
d,e=story(second=False); P="correct horse 1"
s=Drive("Second",mb=1800); cli("drive",DB,s.root,"Second")
a=App(DB,wait=5); idle(a); closeall(a); size(a,1500,960,40,20)
def ed(h,id): return [c for c in kids(h) if win32gui.GetDlgCtrlID(c)==id][0]
def settext(h,id,t):
    c=ed(h,id); front(a,h); U.SetFocus(c); U.SendMessageW(c,0xC,0,t); U.SendMessageW(h,0x111,(0x300<<16)|id,c); time.sleep(.3)
def passphrase():
    front(a); a.keys("^5"); time.sleep(.6); page=a.win.handle
    pressb(page,"Set a passphrase"); showtops(a,"p1"); h=tops(a)[0]
    settext(h,1011,"abc"); snap(a,"p2-short",h); print(dtext(h)); settext(h,1011,P); settext(h,1012,"correct horse 2"); snap(a,"p3-differ",h); clip(h,"p3"); 
    settext(h,1012,P); snap(a,"p4-ok",h); 
    for c in kids(h):
        if win32gui.GetDlgCtrlID(c)==1: win32gui.PostMessage(c,0xF5,0,0)
    time.sleep(3); showtops(a,"p5-after")
    for k in range(4):
        t=tops(a)
        if not t: break
        a.keys("{ESC}"); time.sleep(1); showtops(a,f"p6-{k}")
    snap(a,"p7-tab"); 
step(passphrase)
def encdb():
    pressb(a.win.handle,"Encrypt the database file"); showtops(a,"q1"); 
    if tops(a): a.keys("{ENTER}"); time.sleep(2); showtops(a,"q2"); closeall(a)
    idle(a); snap(a,"q3-tab")
step(encdb)
def encfolder():
    front(a); a.keys("^1"); treepick(a,"Documents","Tax"); pressb(a.win.handle,"Encrypt it"); showtops(a,"f1"); 
    if tops(a): a.keys("{ENTER}"); time.sleep(1.5); showtops(a,"f2"); closeall(a)
    snap(a,"f3-files"); a.keys("^5"); time.sleep(.6); snap(a,"f4-enctab")
step(encfolder)
def star():
    front(a); a.keys("^1"); treepick(a,"Pictures","Summer"); pressb(a.win.handle,"Star it"); showtops(a,"s1"); os.makedirs(r"C:\Users\Anna\Dropbox",exist_ok=True)
    answer(a,"Add an extra place"); time.sleep(2); showtops(a,"s2")
    def pick(path):
        h=tops(a)[0]; es=[c for c in kids(h) if win32gui.GetClassName(c)=="Edit"]; U.SendMessageW(es[0],0xC,0,path); pressb(h,"Choose this folder"); time.sleep(1.5)
    pick(r"C:\Users\Anna\Dropbox"); showtops(a,"s3-place"); h=tops(a)[0]; clip(h,"s3"); settext(h,1101,"Dropbox"); win32gui.PostMessage([c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1][0],0xF5,0,0); time.sleep(1); showtops(a,"s4-oneword")
    while len(tops(a))>1: a.keys("{ESC}"); time.sleep(.6)
    h=tops(a)[0]; settext(h,1101,"Dropbox folder on the laptop"); settext(h,1120,"1"); snap(a,"s5",h); win32gui.PostMessage([c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1][0],0xF5,0,0); time.sleep(2); showtops(a,"s6"); closeall(a); idle(a)
    front(a); a.keys("^4"); time.sleep(.8); snap(a,"s7-tab"); pressb(a.win.handle,"Back up starred files to it"); time.sleep(3); showtops(a,"s8"); idle(a); time.sleep(1); snap(a,"s9-tab"); print(loglines(a,10))
step(star); step(closeall,a)
def settings():
    cmd(a,707,"t1",keep=True); h=tops(a)[0]
    settext(h,1125,"3"); time.sleep(1.5); snap(a,"t2",h); clip(h,"t2")
    settext(h,1125,"0"); time.sleep(1); snap(a,"t2-zero",h); win32gui.PostMessage([c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1][0],0xF5,0,0); time.sleep(1); showtops(a,"t2-zero-ok")
    while len(tops(a))>1: a.keys("{ESC}"); time.sleep(.6)
    settext(h,1125,"3"); 
    for cid in (1131,1132,1138):
        c=ed(h,cid); n=U.SendMessageW(c,0x146,0,0); its=[]
        for i in range(n): b=ctypes.create_unicode_buffer(200); U.SendMessageW(c,0x148,i,b); its.append(b.value)
        print(cid,its,"now",U.SendMessageW(c,0x147,0,0)); U.SendMessageW(c,0x14E,0 if cid!=1138 else n-1,0); U.SendMessageW(h,0x111,(1<<16)|cid,c)
    pressb(h,"Several drives"); showtops(a,"t3-several"); 
    if len(tops(a))>1: a.keys("{ENTER}"); time.sleep(.5)
    pressb(h,"Let other"); pressb(h,"Don't keep"); snap(a,"t4",h); win32gui.PostMessage([c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1][0],0xF5,0,0); time.sleep(2); showtops(a,"t5-after-ok"); closeall(a); snap(a,"t6-main"); print(loglines(a,8))
    cmd(a,707,"t7-again"); 
    front(a); a.keys("^2"); time.sleep(.7); snap(a,"t8-next"); a.keys("^3"); time.sleep(.6); snap(a,"t8-local")
step(settings)
def job():
    for i in range(10): wr(rf"{A}\Videos\Film {i:02d}.mp4", random.randbytes(60_000_000))
    front(a); a.keys("^1"); a.keys("{F5}"); time.sleep(3); idle(a); closeall(a); a.close(); 
    b=App(DB,wait=4); showtops(b,"j0-open-pass"); 
    if tops(b):
        h=tops(b)[0]
        def s2(t): c=ed(h,1011); front(b,h); U.SendMessageW(c,0xC,0,t); time.sleep(.3); win32gui.PostMessage([c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1][0],0xF5,0,0); time.sleep(3)
        s2("wrong pass"); showtops(b,"j1-wrong"); s2(P); 
    print(b.alive()); time.sleep(3); 
    ws=[]; win32gui.EnumWindows(lambda w,_: ws.append(w) or True,None)
    import win32process
    m=[w for w in ws if win32gui.GetClassName(w)=="BrodalfMain" and win32process.GetWindowThreadProcessId(w)[1]==b.p.pid][0]
    b.win=b.app.window(handle=m).wrapper_object(); idle(b); showtops(b,"j2"); closeall(b); size(b,1500,960,40,20); snap(b,"j3-main")
    post(b,"Back up to every plugged-in drive"); time.sleep(1.5); showtops(b,"j4")
    if tops(b):
        h=tops(b)[0]; c=[c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1011]
        if c: U.SendMessageW(c[0],0xC,0,P); win32gui.PostMessage([c for c in kids(h) if win32gui.GetDlgCtrlID(c)==1][0],0xF5,0,0); time.sleep(1.5)
        showtops(b,"j4b")
    for n in (4,5,2,6,3): front(b); b.keys(f"^{n}"); time.sleep(.4); snap(b,f"j5-tab{n}")
    idle(b,300); time.sleep(1); showtops(b,"j6"); closeall(b); 
    for n in (4,5,3): b.keys(f"^{n}"); time.sleep(.6); snap(b,f"j7-tab{n}")
    print(loglines(b,20)); cmd(b,716,"j8-sheet"); b.close()
step(job)
E2={"BRODALF_PASSPHRASE":P}
for c in (["status",DB],["options",DB],["places",DB],["need",DB]): step(lambda c=c: cli(*c,env=E2))
for r in (d.root,s.root,r"C:\Users\Anna\Dropbox"):
    fs=[p for p in glob.glob(r+"/**/*",recursive=True) if os.path.isfile(p)]; print(r,len(fs)); print("\n".join(p for p in fs if "Tax" in p or ".brodalf" in p.lower() or "BRODALF\\" in p and p.count("\\")<4)[:2500])
print(open(DB,"rb").read(16))
