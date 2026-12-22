from kit import *
R,B=base(120,0); D=W+r"\Documents"; P=W+r"\Photos"
a=A(DB); a.maxi(); a.idle()
def big():
    b=[c for c in a.win.descendants(class_name="Button") if c.control_id()==125][0]; print("BIG",repr(b.window_text())); b.click(); time.sleep(1)
def wiped():
    print(ps(f"Format-Volume -DriveLetter {B.letters[0]} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false"))
    a.win.minimize(); time.sleep(1); a.win.maximize(); a.win.set_focus(); time.sleep(3); a.idle(); a.see("a-active")
    a.tab(1); a.sel("Documents","y0"); a.row(129,"doc 000"); a.det(); a.tab(3); a.see("a-local")
    a.menu("Tools->Files at risk..."); a.see("a-risk"); a.press("Set it up again"); time.sleep(1); a.see("a-risk-2"); a.clear()
    B.unplug(); time.sleep(3); B.plug(); time.sleep(6); a.see("a-plug"); a.press("Yes, it was wiped",quiet=True); a.see("a-plug2"); a.press("Set it up again",quiet=True); time.sleep(2); a.idle(); a.see("a-done"); a.clear()
def badid():
    p=[os.path.join(b,f) for b,_,fs in os.walk(R.root+"BRODALF") for f in fs if f=="BRODALF.media"][0]; put(p,b"garbage"); R.unplug(); time.sleep(3); R.plug(); time.sleep(6); a.see("b-plug"); a.press("Not now"); time.sleep(1); a.see("b-after"); a.tab(3); a.see("b-local")
    a.button("Set it up again"); time.sleep(1); a.see("b-again"); a.press("Move it aside",quiet=True); time.sleep(1); a.see("b-which"); a.press("Red",quiet=True); time.sleep(1); a.see("b-3"); a.press("Set it up again",quiet=True); a.press("It is that drive",quiet=True); a.idle(); a.see("b-end"); a.clear()
def noid():
    p=[os.path.join(b,f) for b,_,fs in os.walk(R.root+"BRODALF") for f in fs if f=="BRODALF.media"]; print(p)
    if p: os.chmod(p[0],0o666); os.remove(p[0]); a.win.minimize(); time.sleep(1); a.win.maximize(); a.win.set_focus(); time.sleep(4); a.idle(); a.see("c-noid"); a.clear()
def samelabel():
    G=Drive("Red",mb=900); time.sleep(6); a.see("d-0"); a.press("Set it up as a backup drive",quiet=True); time.sleep(1); a.see("d-1"); a.press("No, set it up as a new",quiet=True); time.sleep(1); a.see("d-2")
    for w in a.dialogs():
        for c in w.descendants(class_name="Edit"): print("NAME",repr(c.window_text()))
    a.clear(); G.unplug(); time.sleep(3)
def ransom():
    for b,_,fs in os.walk(D):
        for f in fs:
            p=os.path.join(b,f); d=open(p,"rb").read(); put(p+".locked",bytes(x^0x5a for x in d)); os.remove(p)
    for f in os.listdir(P+r"\2024"): put(P+"\\2024\\"+f,random.randbytes(200000))
    a.scan(); a.see("e-scan"); 
    a.clear(); a.see("e-window"); big(); a.see("e-big"); a.clear()
    try: a.button("Review"); a.see("e-review"); a.press("Restore all of these",quiet=True); time.sleep(1); a.folder(out("undo")); time.sleep(2); a.see("e-restore"); a.press("Restore",quiet=True); a.idle(); a.see("e-restored"); a.clear()
    except Exception as e: print(e)
    print(len(tree(W+r"\out\undo"))); cli("restore",DB,out("undo2"),"--changed"); cli("roots",DB); cli("need",DB)
for f in(wiped,badid,noid,samelabel,ransom):
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
