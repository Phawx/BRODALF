from lab import *
import random, traceback, shutil, hashlib
random.seed(7); S={}; W=Path("C:/Work"); D=W/"Documents"; DB="C:/Work/my.brodalf"
def step(f):
    print("=====", f.__name__, time.strftime("%H:%M:%S"))
    try: f()
    except Exception: traceback.print_exc()
def dl(a,tag):
    for w in a.dialogs():
        try: print("DIALOG",tag); print(a.texts(w))
        except Exception as e: print(e)
def story(once):
    tag="once" if once else "never"
    for x in (D,W/"Old PC copy",W/"dead",W/"back"): shutil.rmtree(x,ignore_errors=True)
    for x in W.glob("*.brodalf*"): x.unlink()
    D.mkdir(parents=True)
    for i in range(200): p=D/f"letters {i%5}"/f"letter {i}.txt"; p.parent.mkdir(exist_ok=True); p.write_text(f"letter {i}")
    (D/"Thesis").mkdir(); 
    for i in range(12): (D/"Thesis"/f"chapter {i+1}.txt").write_text(f"chapter {i+1}, first draft")
    red=Drive("Red"+tag,fs="ntfs",mb=1500); blue=Drive("Blue"+tag,fs="exfat",mb=1500)
    cli("new",DB,D,quiet=True); cli("drive",DB,red.root,"Red","--yes",quiet=True); cli("drive",DB,blue.root,"Blue","--yes",quiet=True); cli("backup",DB,"Red","Blue","--scan",quiet=True)
    if once:
        cli("skip",DB,"--add","Thesis/",quiet=True); cli("scan",DB); cli("skip",DB,"--reset",quiet=True); cli("scan",DB)
    shutil.copytree(D,W/"Old PC copy")
    for i in range(12): (D/"Thesis"/f"chapter {i+1}.txt").write_text(f"chapter {i+1}, FINAL VERSION as handed in")
    (D/"letters 0"/"letter 0.txt").write_text("letter 0, new version")
    cli("backup",DB,"Red","Blue","--scan"); cli("need",DB)
    print("--- A: the PC died; an older copy of Documents is what the new PC has; database recovered from the drives")
    D.rename(W/"dead"); shutil.copytree(W/"Old PC copy",D); cli("recover",red.root,blue.root,"C:/Work/a.brodalf"); cli("need","C:/Work/a.brodalf")
    a=App("C:/Work/a.brodalf",wait=9); a.shot(f"{tag}-A1"); dl(a,"A1"); a.keys("{ESC}"); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(8); a.shot(f"{tag}-A2"); dl(a,"A2"); a.keys("{ESC}"); a.close()
    shutil.rmtree(W/"back",ignore_errors=True); cli("restore","C:/Work/a.brodalf",W/"back"); print("restored chapter 1:",(W/"back"/"Thesis"/"chapter 1.txt").read_text(),"| letter 0:",(W/"back"/"letters 0"/"letter 0.txt").read_text())
    print("--- B: the new PC has the letters, copied back by hand, and no Thesis yet")
    shutil.rmtree(D); shutil.copytree(W/"dead",D); shutil.rmtree(D/"Thesis"); cli("recover",red.root,blue.root,"C:/Work/b.brodalf"); cli("need","C:/Work/b.brodalf")
    a=App("C:/Work/b.brodalf",wait=9); a.shot(f"{tag}-B1"); dl(a,"B1"); a.close()
    shutil.rmtree(W/"back"); cli("restore","C:/Work/b.brodalf",W/"back"); print("restored Thesis:",os.path.isdir(W/"back"/"Thesis"))
    red.delete(); blue.delete()
def never(): story(False)
def once(): story(True)
def many():
    M=W/"Many"; t=time.time()
    for d in range(1000):
        (M/f"d{d//50}"/f"e{d}").mkdir(parents=True)
        for i in range(100): (M/f"d{d//50}"/f"e{d}"/f"{i}.txt").write_text(f"{d} {i}")
    print("made 100,000",time.time()-t); r=Drive("Big",fs="ntfs",mb=3000); m="C:/Work/many.brodalf"
    for c in (("new",m,M),("scan",m),("drive",m,r.root,"Big","--yes"),("backup",m,"Big","--scan"),("backup",m,"Big","--scan"),("need",m)):
        t=time.time(); cli(*c); print("took",round(time.time()-t,1))
    t=time.time(); a=App(m,wait=5); a.shot("many-1")
    import ctypes
    def ping():
        t=time.time(); r=ctypes.c_size_t(); ctypes.windll.user32.SendMessageTimeoutW(a.win.handle,0,0,0,0,20000,ctypes.byref(r)); return round(time.time()-t,2)
    (M/"d1"/"e50"/"0.txt").write_text("changed"); a.menu("Tools->Back up to every plugged-in drive"); w=[]
    for k in range(40): w.append(ping()); time.sleep(.3)
    print("window answers in, at worst",max(w)); a.shot("many-2"); a.close()
for f in (never,once,many): step(f)
