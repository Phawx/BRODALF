from kit import *
R,B=base(120,60,rmb=3000,bmb=3000); D=W+r"\Documents"; S=src(); T0=tree(D)
a=A(DB); a.maxi(); a.idle()
def pull(d,t=0): threading.Timer(t,d.unplug).start()
import threading
def yankcheck():
    a.tab(3); a.row(237,"Red"); a.button("Check every copy"); time.sleep(1); threading.Timer(1.3,R.unplug).start(); a.press("Check every",quiet=True,wait=.1); time.sleep(3); a.idle(); a.see("a-pull"); a.clear(); a.see("a-after"); R.plug(); time.sleep(4); a.see("a-re"); a.clear(); a.tab(3); a.row(237,"Red"); print(a.alltext(238))
def killcheck():
    global a
    a.tab(3); a.row(237,"Blue"); a.button("Check every copy"); a.press("Check every",quiet=True,wait=.1); time.sleep(1.2); print("busy",a.busy()); a.kill(); a=A(DB); a.maxi(); a.idle(); a.see("b-re"); a.clear(); a.tab(3); a.row(237,"Blue"); print(a.alltext(238))
def destpull():
    F=Drive("Dest",mb=3000); time.sleep(5); a.press("Never ask"); a.tab(6); a.button("Restore everything"); time.sleep(1); threading.Timer(4,F.unplug).start(); a.folder(F.root); a.press("Restore",quiet=True,wait=.1); time.sleep(4); a.idle(); a.see("c-1"); a.clear(); a.tab(6); a.see("c-2"); F.plug(); time.sleep(5); a.see("c-3"); a.button("Continue the restore"); a.idle(); a.see("c-4"); a.clear(); print("dest",sum(1 for b,_,f in os.walk(F.root) for x in f if "tmp" not in x),[x for b,_,f in os.walk(F.root) for x in f if "tmp" in x])
    F.delete()
def dbdrive():
    global a
    a.close(); E=Drive("Ext",mb=600); shutil.copy(DB,E.root+"ext.brodalf"); a=A(E.root+"ext.brodalf"); a.maxi(); a.idle(); a.see("d-0"); a.press("Never ask",quiet=True); a.clear(); put(D+r"\new.txt",b"new"); E.unplug(); time.sleep(2); a.see("d-1"); a.clear(); a.scan(); a.see("d-2"); a.clear(); a.allback(); a.see("d-3"); a.clear(); a.close(); a.see("d-4") if a.alive() else print("closed"); 
    if a.alive(): a.kill()
def spread():
    global a
    a=None; X=Drive("S1",mb=1300); Y=Drive("S2",mb=1700); Z=Drive("S3",mb=2600); d2=W+r"\two.brodalf"
    cli("new",d2,D,W+r"\Photos",quiet=True); cli("scan",d2,quiet=True)
    for n,x in(("One",X),("Two",Y),("Three",Z)): cli("drive",d2,x.root,n,"--location","Box "+n,quiet=True)
    a=A(d2); a.maxi(); a.idle(); a.see("e-0"); a.cmd(108); a.see("e-menu"); a.keys("{DOWN}{ENTER}"); a.idle(); a.see("e-1"); a.clear(); a.allback(); a.see("e-2"); a.clear(); a.tab(3); a.see("e-3"); Z.unplug(); time.sleep(2); a.clear()
    a.tab(3); a.row(237,"Three"); a.button("More"); a.keys("m"); time.sleep(1); a.see("e-4"); a.press("It is broken"); a.see("e-5"); a.clear(); Y.unplug(); time.sleep(3); a.see("e-6"); a.tab(6); a.button("Restore everything"); a.press("Restore them",quiet=True); a.folder(out("sp")); a.see("e-7"); a.press("Restore",quiet=True); a.idle(); a.see("e-8"); a.clear(); a.tab(6); a.see("e-9"); X.unplug(); Y.plug(); time.sleep(4); a.see("e-10"); a.clear(); a.tab(6); a.button("Continue the restore"); a.idle(); a.see("e-11"); a.clear(); cmp(src(),W+r"\out\sp","src","sp")
for f in(yankcheck,killcheck,destpull,dbdrive,spread): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
