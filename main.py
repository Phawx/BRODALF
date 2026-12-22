import sys
from jlib import *
import jlib
from util import w, cmp, tree
OUTL=open(OUT/"log.txt","w",buffering=1,encoding="utf-8"); sys.stdout=OUTL
W="C:\\work"
def esc():
    for _ in range(3):
        if dlgs(): A[0].keys("{ESC}"); time.sleep(.7)
def tests(root): return [os.path.join(p,f) for p,_,fs in os.walk(root) for f in fs if "drive-test" in p]
def tmps(root): return [f for _,_,x in os.walk(root) for f in x if f.endswith("-tmp")]
S=W+"\\src"
for i in range(3000): w(f"{S}\\d{i//100:02}\\f{i}.bin",os.urandom(30000))
DB=W+"\\Home.brodalf"
src=Drive("Src",mb=1500); cli("new",DB,S,quiet=True); cli("option",DB,"reserve_mb","0",quiet=True); cli("drive",DB,src.root,"Src",quiet=True); cli("backup",DB,"Src","--scan",quiet=True)
T=Drive("Tst",mb=2500,fs="exfat"); cli("drive",DB,T.root,"Tst",quiet=True)
@step("cli: drive test pulled while it writes")
def _():
    p=subprocess.Popen([CLI,"drive-test",DB,"Tst","write","--yes"],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    t=time.time()
    while time.time()-t<60:
        try: n=sum(os.path.getsize(x) for x in tests(T.root))
        except OSError: n=0
        if n>50<<20: break
        time.sleep(.02)
    T.unplug(); o=p.communicate(timeout=300)[0].decode("utf-8","replace"); print("exit",p.returncode,"after",n,"bytes\n"+o[-1500:])
    T.plug(); time.sleep(1); print("on the drive:",len(tests(T.root))); cli("status",DB); print("after status:",[(os.path.basename(x),os.path.getsize(x)) for x in tests(T.root)][:5]); cli("drive-test",DB,"Tst","read"); cli("drive-test",DB,"Tst","remove"); print("at the end:",tests(T.root)[:5])
@step("cli: drive test killed at once")
def _():
    p=subprocess.Popen([CLI,"drive-test",DB,"Tst","write","--yes"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    t=time.time()
    while time.time()-t<60 and not tests(T.root): time.sleep(.01)
    p.kill(); p.wait(); print("on the drive:",len(tests(T.root))); cli("drives",DB); print("after:",len(tests(T.root)))
@step("window: restore, destination pulled")
def _():
    G=jlib.D=Drive("Dst",mb=1500)
    start(DB); idle(); esc(); tab(6); click("Restore everything"); time.sleep(1.5); folder_dialog(G.root); time.sleep(1); dump("restore-ask",main=False)
    r=Path(G.root); click("Restore 3,000")
    t=time.time(); n=0
    while time.time()-t<60:
        try: n=sum(len(f) for _,_,f in os.walk(G.root))
        except OSError: n=0
        if n>300: break
        time.sleep(.02)
    G.unplug(); say("pulled at",n); time.sleep(5); idle(60); dump("dest-pulled"); print("LOG",log()); esc(); time.sleep(1); shot("dest-pulled-tab")
    print("continue enabled:",[c.is_enabled() for c in A[0].win.descendants() if c.control_id()==270])
    click("Continue the restore"); time.sleep(3); dump("continue-while-away"); esc(); idle(30)
    G.plug(); time.sleep(6); dump("dest-back",main=False); esc(); print("temps:",tmps(G.root))
    click("Continue the restore"); time.sleep(3); idle(100); dump("continued"); print("LOG",log()[-3000:]); esc()
    print("temps:",tmps(G.root)); print("continue enabled:",[c.is_enabled() for c in A[0].win.descendants() if c.control_id()==270])
    from util import tree
    a=tree(S); b={k:v for k,v in tree(G.root).items()}
    H={v[2] for v in b.values() if isinstance(v,tuple) and len(v)==3}; print("### missing after continue:",sum(1 for v in a.values() if isinstance(v,tuple) and v[2] not in H))
@step("window: drive test pulled")
def _():
    esc(); tab(3); time.sleep(1)
    l=ctl(237)
    for i in range(l.item_count()):
        if l.get_item(i,0).text()=="Tst": l.get_item(i).select(); l.get_item(i).click_input()
    time.sleep(1); click("More"); show_popup(); pick("Test the drive"); time.sleep(1.5); dump("test-ask",main=False); click("Test it")
    t=time.time(); n=0
    while time.time()-t<60:
        try: n=sum(os.path.getsize(x) for x in tests(T.root))
        except OSError: n=0
        if n>50<<20: break
        time.sleep(.02)
    T.unplug(); say("pulled at",n); time.sleep(5); idle(60); dump("test-pulled"); print("LOG",log()[-2500:]); esc()
    T.plug(); time.sleep(8); dump("test-back"); print("LOG",log()[-2500:]); print("### test files after plugging in:",[(os.path.basename(x),os.path.getsize(x)) for x in tests(T.root)][:5]); esc()
@step("window: more than one destination trouble")
def _():
    # contents under two names, one never backed up, a full destination
    w(S+"\\new.bin","never backed up"); cli("scan",DB,quiet=True)
    esc(); A[0].close(); small=Drive("Small",mb=40); start(DB); idle(); esc(); tab(6); click("Restore everything"); time.sleep(1.5); folder_dialog(small.root); time.sleep(1); dump("small-ask",main=False)
    try: click("Restore 3,"); time.sleep(1.5); dump("small-ask2",main=False); click("Restore anyway")
    except Exception as e: say(e)
    time.sleep(3); idle(60); dump("small-done"); print("LOG",log()[-2500:]); esc()
@step("window: check with a copy accepted as damaged")
def _():
    esc(); A[0].close()
    w(S+"\\d00\\f7.bin",os.urandom(30001)); cli("backup",DB,"Src","--scan",quiet=True)
    k=0
    for p,_,fs in os.walk(src.root):
        for x in fs:
            if x.startswith("f7") and os.path.getsize(os.path.join(p,x))==30000:
                f=os.path.join(p,x); st=os.stat(f); h=open(f,"r+b"); h.seek(100); h.write(b"damage"); h.close(); os.utime(f,ns=(st.st_atime_ns,st.st_mtime_ns)); k+=1; print("damaged",f)
    cli("check",DB,"Src"); cli("check",DB,"Src","--accept-old"); cli("check",DB,"Src")
    start(DB); idle(); esc(); tab(3); time.sleep(1); l=ctl(237)
    for i in range(l.item_count()):
        if l.get_item(i,0).text()=="Src": l.get_item(i).select(); l.get_item(i).click_input()
    time.sleep(1); click("Check every copy"); time.sleep(2); dump("check-ask",main=False)
    if dlgs():
        for b in ("Check","Yes"):
            try: click(b); break
            except Exception: pass
    idle(100); dump("check-done"); print("LOG",log()[-2000:]); esc()
@step("end")
def _(): A[0].close(); cli("status",DB)
