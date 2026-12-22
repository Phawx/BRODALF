from kit import *
files(80,0); R=random.Random(5)
for i in range(80): put(rf"{W}\Photos\2024\P{i:03}.jpg",R.randbytes(20000))


import kit; kit.files=lambda *a:None
R,B=base(0,0); D=W+r"\Documents"; P=W+r"\Photos"; S=src(); T0=tree(D)
def op():
    global a
    a=A(DB); a.maxi(); a.idle()
op()
def ransom():
    for root,ren in((D,True),(P,False)):
        for b,_,fs in os.walk(root):
            for f in fs:
                p=os.path.join(b,f); d=open(p,"rb").read(); open(p,"wb").write(bytes(x^0x5a for x in d))
                if ren: os.rename(p,p+".locked")
    a.scan(); a.see("a-0"); a.press("Leave it for now"); a.see("a-1"); a.allback(); a.see("a-2"); a.press("Show the changed"); a.see("a-3"); a.press("Restore all of these"); a.folder(out("chg")); a.see("a-4"); a.press("Restore",quiet=True); a.idle(); a.see("a-5"); a.clear(); cmp(S,W+r"\out\chg","S","chg"); a.see("a-6")
def restoreroot():
    shutil.rmtree(D); shutil.rmtree(P); os.makedirs(P); 
    for k in S:
        if k.startswith("Photos"): os.makedirs(os.path.dirname(W+"\\"+k),exist_ok=True); shutil.copy2(W+"\\out\\chg\\"+k,W+"\\"+k)
    a.scan(); a.see("b-0"); a.clear(); a.menu("Tools->Change where a backup root is..."); a.see("b-1"); a.press("Restore it from"); a.see("b-2"); a.folder(out("back")); a.see("b-3"); a.press("Restore",quiet=True); a.idle(); a.see("b-4"); a.press("Use",quiet=True) or a.press("Yes",quiet=True) or a.press("Back up",quiet=True); a.idle(); a.see("b-5"); a.clear(); cmp(T0,W+r"\out\back","T0","back"); print(a.alltext(130)); a.allback(); a.see("b-6"); a.clear()
def badid():
    q=[os.path.join(b,f) for b,_,fs in os.walk(R.root) for f in fs if f=="BRODALF.media"][0]; ps(f"attrib -h -r -s {q}"); open(q,"wb").write(b"\0"*60); R.unplug(); time.sleep(2); R.plug(); time.sleep(5); a.see("c-0"); a.press("Not now"); a.see("c-1"); a.tab(3); a.row(237,"Red"); a.see("c-1b"); a.button("Set up a drive"); a.see("c-2"); a.keys("{ESC}"); a.clear(); R.unplug(); time.sleep(2); R.plug(); time.sleep(5); a.press("Move it aside"); a.see("c-3"); a.press("Red",quiet=True); a.see("c-4"); a.press("Set it up again",quiet=True); a.press("It is",quiet=True); a.idle(); a.see("c-5"); a.clear(); a.tab(3); a.see("c-6")
def wrongdb():
    a.close(); shutil.copy(DB,W+r"\old.bak"); op(); a.clear(); put(P+r"\newer.jpg",b"z"*9000); put(P+r"\2024\P001.jpg",b"edited"*1000); a.scan(); a.allback(); a.clear(); a.close(); shutil.copy(W+r"\old.bak",DB); op(); a.see("d-0"); a.clear(); a.see("d-1"); a.allback(); a.see("d-2"); a.clear()
def full():
    for i in range(20): put(rf"{P}\big\b{i:02}.mp4",os.urandom(1<<20)*60)
    a.scan(); a.see("e-0"); a.allback(); a.see("e-1"); a.clear(); a.see("e-2"); a.tab(3); a.see("e-3"); a.menu("View->Files at risk, and which drive to plug in..."); a.see("e-4"); a.clear(); a.cmd(108); a.see("e-5"); a.keys("{ESC}"); 
def damagedfull():  # damaged copies on a full drive: repair possible?
    damage_(B,("P002.jpg","P003.jpg")); G=None
    n=int(ps(f"(Get-Volume -DriveLetter {B.root[0]}).SizeRemaining").strip()); print("free",n); a.tab(3); a.row(237,"Blue"); a.button("Check every copy"); a.press("Check every",quiet=True); a.idle(); a.see("f-0"); a.press("Back up to Blue",quiet=True); a.idle(); a.see("f-1"); a.clear()
for f in(ransom,restoreroot,badid,wrongdb,full,damagedfull): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
