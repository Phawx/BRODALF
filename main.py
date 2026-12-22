from kit import *
R,B=base(120,0); D=W+r"\Documents"; S=src(); T0=tree(D)
a=A(DB); a.maxi(); a.idle()
def scan(): a.menu("Tools->Scan the backup roots for changes now"); a.idle()
def allback(): a.menu("Tools->Back up to every plugged-in drive"); a.idle()
def enc(ren):
    for b,_,fs in os.walk(D):
        for f in fs:
            p=os.path.join(b,f); d=open(p,"rb").read(); open(p,"wb").write(bytes(x^0x5a for x in d)); 
            if ren: os.rename(p,p+".locked")
    put(D+r"\READ_ME.txt",b"pay")
def inplace():
    enc(False); scan(); a.see("a-scan"); a.clear(); allback(); a.see("a-guard"); a.press("Show the changed"); a.see("a-list"); a.press("Restore all of these"); a.flow("a-r","@"+out("chg")); a.press("Restore",quiet=True); a.idle(); a.see("a-r2"); a.clear(); cmp(T0,W+r"\out\chg\Documents","T0","chg"); a.see("a-after")
def putback(): 
    shutil.rmtree(D); shutil.copytree(W+r"\out\chg\Documents",D); scan(); a.see("b-putback"); a.clear()
def rename():
    enc(True); scan(); a.see("c-scan"); a.press("The files really were deleted"); a.see("c-del"); a.press("Yes",quiet=True); a.idle(); a.see("c-del2"); a.clear(); a.see("c-hdr"); allback(); a.see("c-guard"); a.press("Show the changed"); a.see("c-list"); a.press("Restore all of these"); a.flow("c-r","@"+out("ren")); a.press("Restore",quiet=True); a.idle(); a.clear(); cmp(T0,W+r"\out\ren\Documents","T0","ren")
def rename_leave():
    shutil.rmtree(D); shutil.copytree(W+r"\out\chg\Documents",D); scan(); a.clear(); scan(); a.see("d-0"); enc(True); scan(); a.see("d-1"); a.press("Restore it from"); a.flow("d-r","@"+out("root")); a.press("Restore",quiet=True); a.idle(); a.see("d-r2"); a.clear(); cmp(T0,W+r"\out\root","T0","root")
def everything():
    a.clear(); shutil.rmtree(D); a.tab(6); scan(); a.see("e-gone"); a.clear(); a.button("Restore everything"); a.see("e-1"); a.press("Restore them too",quiet=True); a.folder(out("all")); a.see("e-2"); a.press("Restore",quiet=True); a.idle(); a.see("e-3"); a.clear(); cmp(S,W+r"\out\all","S","all")
    put(W+r"\out\all\Documents\y0\doc 000.txt",b"mine"); a.button("Restore everything"); a.press("Restore them too",quiet=True);a.folder(out("all")); a.see("e-4"); a.press("Keep both"); a.see("e-4b"); a.press("Restore",quiet=True); a.idle(); a.see("e-5"); a.clear(); cmp(S,W+r"\out\all","S","all2")
def test():
    a.clear(); a.tab(3); a.row(237,"Blue"); a.button("More"); a.see("f-more"); a.keys("{ESC}"); 
    G=Drive("Green",mb=1300); time.sleep(5); a.see("f-new"); a.press("Set it up"); a.see("f-name"); a.keys("{ENTER}"); time.sleep(2); a.see("f-testask"); a.press("Test it first"); time.sleep(1); a.see("f-testing"); a.idle(300); a.see("f-tested"); a.clear(); a.see("f-hdr"); G.unplug(); time.sleep(3); a.see("f-un"); G.plug(); time.sleep(5); a.see("f-re"); a.press("Read"); a.idle(300); a.see("f-read"); a.clear(); a.see("f-end"); print(os.listdir(G.root))
def pulltest():
    G=Drive("Grey",mb=2500); time.sleep(5); a.press("Set it up"); time.sleep(1); a.keys("{ENTER}"); time.sleep(2); a.press("Test it first"); time.sleep(1.5); a.see("g-t"); G.unplug(); a.idle(); a.see("g-pulled"); a.clear(); G.plug(); time.sleep(5); a.see("g-re"); a.press("Read",quiet=True); a.idle(); a.see("g-read"); a.clear(); a.tab(3); a.see("g-local")
for f in(inplace,putback,rename,rename_leave,everything,test,pulltest): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
