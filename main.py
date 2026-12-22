from kit import *
R,B=base(120,0); D=W+r"\Documents"; S=src(); T0=tree(D)
a=A(DB); a.maxi(); a.idle()
def enc():
    for b,_,fs in os.walk(D):
        for f in fs:
            p=os.path.join(b,f); d=open(p,"rb").read(); open(p,"wb").write(bytes(x^0x5a for x in d)); os.rename(p,p+".locked")
def ransom():
    enc(); a.scan(); a.see("a-0"); a.press("The files really were deleted"); a.press("Mark them deleted"); a.idle(); a.see("a-1"); a.clear(); a.see("a-2"); a.allback(); a.see("a-guard"); a.press("Show the changed"); a.see("a-list"); a.press("Restore all of these"); a.folder(out("chg")); a.see("a-3"); a.press("Restore",quiet=True); a.idle(); a.clear(); cmp(T0,W+r"\out\chg\Documents","T0","chg")
def undo():
    shutil.rmtree(D); shutil.copytree(W+r"\out\chg\Documents",D); a.scan(); a.see("b-0"); a.clear(); a.allback(); a.see("b-1"); a.clear()
def wiped_no():
    a.sel("Documents","y0"); a.row(129,"doc 000"); L=B.root[0]; ps(f"Format-Volume -DriveLetter {L} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false"); B.unplug(); time.sleep(2); B.plug(); time.sleep(5); a.press("Not now"); time.sleep(2); a.see("c-0"); a.det(); a.det(101); a.tab(3); a.row(237,"Blue"); a.see("c-1"); a.tab(6); print(a.alltext(271)); a.cmd(108); a.see("c-menu"); a.keys("{ESC}"); a.allback(); a.see("c-2"); a.clear(); a.menu("View->Files at risk, and which drive to plug in..."); a.see("c-risk"); a.clear()
def wiped_new():
    a.button("Set it up again"); a.see("d-0"); a.press("No, set it up as a new"); a.see("d-1"); a.clear(); a.see("d-2")
def lost():
    R.unplug(); time.sleep(3); a.tab(3); a.row(237,"Red"); a.button("More"); a.keys("{DOWN 8}"); a.see("e-0"); a.keys("{ESC}"); a.button("More"); a.keys("m"); time.sleep(1); a.see("e-1"); a.press("Mark it lost",quiet=True) or a.press("Lost",quiet=True) or a.press("It is lost",quiet=True); a.see("e-2"); a.clear(); a.see("e-3"); a.sel("Documents"); a.menu("Tools->Restore what is selected..."); a.folder(out("lost")); a.see("e-4"); a.clear()
    a.menu("Tools->Restore deleted files..."); a.see("e-5"); a.clear(); a.menu("View->Files at risk, and which drive to plug in..."); a.see("e-risk"); a.clear()
def found():
    R.plug(); time.sleep(4); a.see("f-0"); a.clear(); a.tab(3); a.row(237,"Red"); a.see("f-1"); 
    try: a.button("Found it")
    except Exception as e: print(e)
    a.see("f-2"); a.press("Found it",quiet=True); a.press("Not now",quiet=True); a.see("f-3"); a.clear()
def cuttest():
    G=Drive("Grey",mb=2500); time.sleep(5); a.press("Set it up"); time.sleep(1); a.keys("{ENTER}"); time.sleep(2); a.press("Test it first"); time.sleep(1.5); G.unplug(); a.idle(); a.see("g-0"); a.clear(); G.plug(); time.sleep(5); a.see("g-1"); a.tab(3); a.row(237,"Grey"); a.see("g-2"); print(a.alltext(238)); a.button("More"); a.see("g-3"); a.keys("{ESC}"); a.button("Back up to it"); a.idle(); a.see("g-4"); a.clear(); print({k:v for k,v in copies(G).items() if "test" in k})
def corrupt():
    global a
    a.close(); b=bytearray(open(DB,"rb").read()); b[20000:60000]=b"\0"*40000; open(DB,"wb").write(b); a=A(DB,wait=5); a.maxi(); a.see("h-0"); a.press("Recover"); time.sleep(2); a.see("h-1"); a.press("Recover it",quiet=True); a.see("h-2"); a.folder(W+r"\rec2.brodalf"); time.sleep(2); a.idle(); a.see("h-3")
for f in(ransom,undo,wiped_no,wiped_new,lost,found,cuttest,corrupt): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
