from w import *
import threading, ctypes
DB=H/"my.brodalf"; roots=[DOC,PIC]; a=None
def big():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text(),c.is_enabled()); c.click(); time.sleep(1); return
def show(t): a.snap(t,0); a.head()
@step("setup: Red backed up")
def _():
    global R
    mk(3,150,60); cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",mb=1500); cli("drive",DB,R.root,"Red",quiet=True)
    cli("backup",DB,"--plugged","--scan",quiet=True); (DOC/"Taxes/doc 003.txt").write_text("tax v2\n"*40); cli("backup",DB,"--plugged","--scan"); (DOC/"Taxes/doc 008.txt").unlink(); R.unplug()
@step("twin drive, person answers as offered first")
def _():
    global a,T
    a=A(DB); a.drain(("OK",),tag="open"); show("open")
    T=Drive("Twin",mb=1500); time.sleep(4)
    a.drain(("Set it up as a backup drive","Red","Set up drive","Back up now","Set it up again","OK","Close"),tag="twin",quiet=6); show("twin"); check([T],roots); print([x for x in tree(T.root) if "catalog" in x])
    (DOC/"Letters/after twin.txt").write_text("only on twin\n"*30)
    a.button("Scan now"); a.drain(("OK","Close"),tag="s"); big(); a.drain(("Back up","OK","Close"),tag="twin2",quiet=5); show("twin2"); check([T],roots)
@step("the first drive again")
def _():
    T.unplug(); time.sleep(2); R.plug(); time.sleep(3); a.drain(("OK","Close"),tag="redback",quiet=6); show("redback")
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(("Restore everything","Restore","Continue","Yes","OK","Close"),tag="r1",folder="C:\\r1",quiet=5); show("r1"); same(DOC,"C:/r1/Documents"); same(PIC,"C:/r1/Pictures")
    cli("status",DB); a.keys("^1"); a.close(); cli("status",DB); cli("need",DB); cli("restore",DB,"C:\\r2")
    R.unplug()
@step("drive too small, locked file, odd names")
def _():
    global a,S
    db2=H/"two.brodalf"; q=Path("C:/work"); (q/"Videos").mkdir(parents=True)
    for i in range(30): (q/f"Videos/clip {i}.mp4").write_bytes(b"\0\0\0\x18ftypmp42"+random.randbytes(20000000))
    for n in("Ünïcode 日本 😀.txt","a"*200+".txt","semi;colon %20 #1 & co.txt",".hidden","no ext","two  spaces .txt","CON file.txt","deep/"+"/".join(["longfolder"*5]*6)+"/x.txt"):
        p="\\\\?\\"+str(q/n).replace("/","\\"); os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"w").write("odd "+n[:5])
    open("\\\\?\\C:\\work\\trailing dot.","w").write("dot"); open("\\\\?\\C:\\work\\Case.txt","w").write("x")
    lk=q/"mail.pst"; lk.write_bytes(random.randbytes(300000)); k=ctypes.windll.kernel32; k.CreateFileW.restype=ctypes.c_void_p; hd=k.CreateFileW(str(lk),0xC0000000,0,None,3,0,None); print("locked",hd)
    cli("new",db2,q,quiet=True); S=Drive("Small",fs="exfat",mb=900)
    a=A(db2); a.drain(("Set it up as a backup drive","No, set it up as a new drive","Set up drive","Back up now","Close","OK"),tag="small",quiet=6); show("small"); check([S],[q])
    k.CloseHandle(ctypes.c_void_p(hd)); 
    L=Drive("Large",mb=3000); time.sleep(4); a.drain(("Set it up as a backup drive","No, set it up as a new drive","Set up drive","Back up now","Close","OK"),tag="large",quiet=6); show("large"); check([S,L],[q])
    a.keys("^6"); time.sleep(1); a.button("Restore everything"); a.drain(("Restore everything","Restore","Continue","Yes","OK","Close"),tag="r3",folder="C:\\r3",quiet=6); show("r3"); same(q,"C:/r3"); print([x for x in os.listdir("\\\\?\\C:\\r3")][:14])
    S.unplug(); L.unplug(); a.drain(("OK","Close"),tag="un"); 
@step("folder moved elsewhere (OneDrive), window")
def _():
    global a
    od=Path("C:/OneDrive"); shutil.move("C:/work",str(od/"work")); Path("C:/work").mkdir(); a.win.set_focus(); a.button("Scan now"); a.drain(("Not now","OK","Close"),tag="moved",quiet=5); show("moved"); 
    for c in a.win.descendants(class_name="Button"):
        if "warning" in c.window_text() and c.is_visible(): c.click(); time.sleep(1); break
    show("moved2"); a.close()
