from kit import *
R,B=base(120,20,rmb=1600,bmb=1600,backup=False); D=W+r"\Documents"; S=src(); T0=tree(D)
a=A(DB); a.maxi(); a.idle()
def yank():
    a.menu("Tools->Back up to every plugged-in drive"); time.sleep(1.2); a.see("a-0"); B.unplug(); 
    for i in range(6): time.sleep(.4); a.shot(f"a-{i+1}")
    a.idle(); a.see("a-end"); a.clear(); a.see("a-after"); B.plug(); time.sleep(3); a.clear(); a.allback(); a.see("a-again"); a.clear()
def yankcheck():
    a.tab(3); a.row(237,"Red"); a.button("Check every copy"); a.press("Check every",quiet=True,wait=.1); time.sleep(.15); print("busy",a.busy()); R.unplug(); a.idle(); a.see("b-pull"); a.clear(); a.see("b-after"); R.plug(); time.sleep(4); a.see("b-re"); a.clear()
def older():
    p=D+r"\y0\doc 000.txt"; put(p,b"version 2 "*100); a.scan(); a.allback(); a.clear(); a.sel("Documents","y0"); a.row(129,"doc 000"); a.det(101)
    c=a.rows(101)
    for i in range(c.item_count()):
        if c.get_item(i).text().startswith("v1"):
            r=c.get_item(i).rectangle(area="text"); c.click_input(button="right",coords=((r.left+r.right)//2,(r.top+r.bottom)//2)); time.sleep(1); break
    a.see("c-menu"); a.keys("{DOWN}{ENTER}"); time.sleep(1); a.see("c-ask"); a.folder(out("ver")); a.see("c-2"); a.press("Restore",quiet=True); a.idle(); a.see("c-3"); a.clear(); print({k:v==T0["y0\\doc 000.txt"] for k,v in tree(W+r"\out\ver").items()})
def older_inplace():
    c=a.rows(101)
    for i in range(c.item_count()):
        if c.get_item(i).text().startswith("v1"):
            r=c.get_item(i).rectangle(area="text"); c.click_input(button="right",coords=((r.left+r.right)//2,(r.top+r.bottom)//2)); time.sleep(1); break
    a.keys("{DOWN}{ENTER}"); time.sleep(1); a.folder(D+r"\y0"); a.see("d-1"); a.press("Restore there",quiet=True); a.see("d-2"); a.press("Restore",quiet=True); a.idle(); a.see("d-3"); a.clear(); a.tab(6); a.see("d-tab"); print(sorted(os.listdir(D+r"\y0"))[:4])
def killrestore():
    global a
    out("kr"); a.tab(6); a.button("Restore everything"); a.press("Restore them",quiet=True); a.folder(W+r"\out\kr"); a.press("Restore",quiet=True,wait=.1); 
    for _ in range(40):
        t=[f for _,_,fs in os.walk(W+r"\out\kr") for f in fs if "tmp" in f]
        if any("mp4" in x for x in t): break
        time.sleep(.05)
    a.kill(); print("tmp",t,len([1 for _,_,fs in os.walk(W+r"\out\kr") for f in fs])); a=A(DB); a.maxi(); a.idle(); a.see("e-re"); a.clear(); print("tmp now",[f for _,_,fs in os.walk(W+r"\out\kr") for f in fs if "tmp" in f]); a.tab(6); a.see("e-tab")
    try: a.button("Continue the restore")
    except Exception as e: print(e); a.button("Restore everything"); a.press("Restore them",quiet=True); a.folder(W+r"\out\kr"); a.see("e-2"); a.press("Restore",quiet=True)
    a.idle(); a.see("e-3"); a.clear(); cmp(src(),W+r"\out\kr","src","kr")
def destfull():
    F=Drive("Small",mb=200); time.sleep(5); a.see("f-new"); a.press("Never"); a.tab(6); a.button("Restore everything"); a.press("Restore them",quiet=True); a.folder(F.root); a.see("f-1"); a.press("Restore",quiet=True); a.idle(); a.see("f-2"); a.clear(); print(len(tree(F.root)))
def destpull():
    F=Drive("Dest",mb=1500); time.sleep(5); a.press("Not now"); a.tab(6); a.button("Restore everything"); a.press("Restore them",quiet=True); a.folder(F.root); a.press("Restore",quiet=True,wait=.1); time.sleep(.5); F.unplug(); a.idle(); a.see("g-1"); a.clear(); a.tab(6); a.see("g-2"); F.plug(); time.sleep(5); a.see("g-3"); a.press("Not now",quiet=True); a.see("g-4"); 
    a.tab(1); a.see("g-5")
def ondrive():
    a.clear(); a.sel("Documents","y1"); a.menu("Tools->Restore what is selected..."); a.folder([R.root+k for k in copies(R) if "Documents" in k][0].split("\\Documents")[0]+"\\Documents"); a.see("h-1"); a.clear()
for f in(yank,yankcheck,older,older_inplace,killrestore,destfull,destpull,ondrive): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
