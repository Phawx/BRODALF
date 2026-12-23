from g import *
import lab
lab.VH=Path("D:/lab-vhd");lab.VH.mkdir(exist_ok=True)
random.seed(9);big=random.randbytes(1<<20)
S=Path("C:/work/Docs");D={}
k=ctypes.windll.kernel32;k.CreateFileW.restype=ctypes.c_void_p;k.CloseHandle.argtypes=[ctypes.c_void_p]
for i in range(4000):wr(S/f"d{i%30}/doc {i}.txt",random.randbytes(6000))
for i in range(4):wr(S/f"v{i}.bin",big*400+bytes([i]))
X=Drive("DbDisk","ntfs",1500);DB=X.root+"my.brodalf"
cli("new",DB,S,quiet=True);cli("scan",DB,quiet=True)
for n in("Ann","Eve"):
    D[n]=Drive(n,"ntfs",6000);cli("drive",DB,D[n].root,n,quiet=True)
def pull(args,after,back):
    p=subprocess.Popen([CLI,*map(str,args)],stdin=subprocess.DEVNULL,stdout=open("C:/p.txt","wb"),stderr=subprocess.STDOUT)
    time.sleep(after);X.unplug();t=time.time();time.sleep(back)
    print("AWAY",repr(open("C:/p.txt","rb").read().decode("utf8","replace")[-900:]));X.plug()
    try:p.wait(300)
    except Exception:print("HANG");p.kill()
    print("PULL",args[0],"after",after,"exit",p.returncode,"done",round(time.time()-t,1),"s after\n",open("C:/p.txt","rb").read().decode("utf8","replace")[-2200:])
@step("cli: small files, database disk pulled 1.5 s in, back after 12 s")
def _():
    for i in range(6000):wr(f"C:/many/f{i%20}/{i}.bin",random.randbytes(8000))
    db=X.root+"two.brodalf";cli("new",db,"C:/many",quiet=True);cli("scan",db,quiet=True);cli("drive",db,D["Ann"].root,"AnnDb",quiet=True)
    pull(["backup",db,"AnnDb"],1.5,12);cli("status",db);cli("check",db,"AnnDb")
    for i in range(3000):wr(f"C:/many/g{i%20}/{i}.bin",random.randbytes(9000))
    pull(["backup",db,"AnnDb","--scan"],1.0,5);pull(["check",db,"AnnDb"],1.0,5);pull(["restore",db,"C:/back"],2.0,5);cli("check",db,"AnnDb")
@step("cli: held by another program, long folder")
def _():
    h=k.CreateFileW(DB.replace("/","\\"),0xC0000000,0,None,3,0,None);t=time.time()
    cli("status",DB);cli("scan",DB);print("took",time.time()-t);k.CloseHandle(ctypes.c_void_p(h));cli("status",DB,quiet=True)
    L="C:/Users/Public/long/"+"/".join(["folder with a long name %d"%i for i in range(12)]);os.makedirs("\\\\?\\"+os.path.abspath(L))
    cli("export",DB,L+"/list.csv");cli("sheet",DB,L+"/sheet.html");cli("new",L+"/x.brodalf","C:/many");cli("scan",L+"/x.brodalf");cli("status",L+"/x.brodalf")
    cli("export",DB,L+" not there/list.csv")
g=None
def bk(name): g.act="bk";g.click(125,"big button");time.sleep(.6);g.dlg()
@step("window: database disk pulled in a backup and back")
def _():
    global g
    g=G(DB,3);g.job("scan",60);g.dlg(shot="open");g.esc();g.a.shot("0");bk("a");time.sleep(3);g.a.shot("run");X.unplug();print("db disk pulled")
    for i in range(4):time.sleep(1.5);g.a.shot(f"gone-{i}");g.dlg()
    print("LOG",g.txt(102)[-1500:]);print("PANEL",g.txt(117),g.txt(124));X.plug();print("back");time.sleep(4);g.a.shot("back");g.dlg();g.job("goes-on",200);g.a.shot("back2");g.dlg();print("LOG",g.txt(102)[-2500:])
@step("window: pulled in a scan, a check, a restore, and with no job")
def _():
    g.esc()
    for i in range(3000):wr(S/f"e{i%30}/doc {i}.txt",random.randbytes(6000))
    g.click(107,"Scan now");time.sleep(.6);X.unplug();time.sleep(3);g.a.shot("scan-gone");g.dlg();X.plug();time.sleep(4);g.job("scan2",90);g.a.shot("scan-back");g.dlg();g.esc()
    X.unplug();time.sleep(2);g.a.shot("idle-gone");g.dlg();g.click(107,"Scan now");time.sleep(2);g.a.shot("idle-gone2");g.dlg();X.plug();time.sleep(4);g.job("idle",60);g.a.shot("idle-back");g.dlg();g.esc()
    print("LOG",g.txt(102)[-2500:])
@step("window: held; damaged; renamed")
def _():
    g.end()
    h=k.CreateFileW(DB.replace("/","\\"),0xC0000000,0,None,3,0,None);a=App(DB,12);a.shot("held")
    for w in a.dialogs():
        print("DIALOG",w.window_text())
        try:print([e.window_text() for e in a.uia(w).descendants() if e.window_text()][:20])
        except Exception as x:print(x)
    k.CloseHandle(ctypes.c_void_p(h));a.p.kill();time.sleep(1)
    cli("status",DB);cli("backup",DB,"--plugged","--scan");cli("check",DB,"Ann")
    b=bytearray(open(DB,"rb").read());b[4096*20+77]^=8;open("C:/dam.brodalf","wb").write(b);cli("status","C:/dam.brodalf");cli("drives","C:/dam.brodalf");cli("need","C:/dam.brodalf")
@step("test_pagefile stories on Windows")
def _():
    for p in list((HERE/"app").rglob("test_pagefile.exe")):
        e=dict(os.environ,BRODALF_PAGEFILE_STORIES="150");r=subprocess.run([str(p),"-n","stories"],env=e,capture_output=True,text=True);print(r.returncode,r.stdout[-3000:])
