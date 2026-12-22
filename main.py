from kit import *
R,B=base(120,4); S=src(); T0=tree(W+r"\Documents")
a=A(DB); a.maxi(); a.idle()
def drivesel(n): a.tab(3); a.row(237,n)
def scan(): a.menu("Tools->Scan the backup roots for changes now"); a.idle()
def allback(): a.menu("Tools->Back up to every plugged-in drive"); a.idle()
def damage():
    damage_(R,("doc 003.txt","IMG_0004.jpg","clip02.mp4")); os.remove([R.root+k for k in copies(R) if k.endswith("doc 007.txt")][0])
    drivesel("Red"); a.button("Check every copy"); a.see("a-1"); a.press("Check every",quiet=True); a.idle(); a.see("a-checked"); a.press("Close",quiet=True); a.clear()
    a.tab(3); a.see("a-local"); a.sel("Documents","y3"); a.row(129,"doc 003"); a.see("a-file")
def damaged_restore():  # damage the only plugged copy of a file, not known, and restore
    B.unplug(); time.sleep(3); a.clear(); damage_(R,("doc 010.txt",)); a.sel("Documents"); a.menu("Tools->Restore what is selected..."); a.flow("b-rest","@"+out("b")); a.press("Restore",quiet=True); a.idle(); a.see("b-end"); a.clear(); cmp(T0,W+r"\out\b\Documents" if os.path.exists(W+r"\out\b\Documents") else W+r"\out\b","T0","b")
    B.plug(); time.sleep(4); a.see("b-plugB"); a.tab(6); a.see("b-tab"); 
    try: a.button("Continue the restore"); a.idle(); a.see("b-cont")
    except Exception as e: print(e)
    cmp(T0,W+r"\out\b","T0","b")
def repair():
    a.clear(); allback(); a.see("c-repair"); a.clear(); print([k for k in copies(R) if "damaged" in k]); drivesel("Red"); a.button("Check every copy"); a.press("Check every",quiet=True); a.idle(); a.see("c-checked"); a.clear(); a.see("c-header")
def older():
    p=W+r"\Documents\y0\doc 000.txt"
    for v in range(2,4): put(p,b"version %d "%v*100); scan(); allback(); a.clear()
    a.sel("Documents","y0"); a.row(129,"doc 000"); a.see("d-file")
    c=a.rows(104)
    for i in range(c.item_count()): print("   det",[c.get_item(i,j).text() for j in range(c.column_count())])
    for w in a.win.descendants(class_name="SysListView32"): print(w.control_id(),w.is_visible(),w.item_count())
    a.keys("{TAB}"); 
def older2():
    for cid in (104,105,106):
        try: 
            c=a.rows(cid)
            for i in range(c.item_count()):
                if "Version 1" in c.get_item(i).text() or c.get_item(i).text().strip() in("1","v1"): print("found",cid,i); a.row(cid,c.get_item(i).text(),"right"); a.see("d-vermenu"); a.keys("{DOWN}{ENTER}"); a.see("d-verask"); a.folder(out("ver")); a.see("d-v2"); a.press("Restore",quiet=True); a.idle(); a.see("d-v3"); a.clear(); print({k:v==T0["y0\\doc 000.txt"] for k,v in tree(W+r"\out\ver").items()}); return
        except Exception as e: print(cid,e)
def wiped():
    a.clear(); L=B.root; print(ps(f"Format-Volume -DriveLetter {L[0]} -FileSystem NTFS -NewFileSystemLabel New -Force -Confirm:$false")); B.unplug(); time.sleep(2); a.see("e-gone"); B.plug(); time.sleep(5); a.see("e-wiped"); 
    a.press("Set it up",quiet=True); a.see("e-w2"); a.press("Yes",quiet=True); a.press("It is the same",quiet=True); a.press("Blue",quiet=True); a.see("e-w3"); a.keys("{ENTER}"); time.sleep(2); a.see("e-w4"); a.press("Back up now",quiet=True); a.idle(); a.see("e-w5"); a.clear(); a.tab(3); a.see("e-local")
def dead():
    a.clear(); R.unplug(); time.sleep(3); drivesel("Red"); a.see("f-sel"); a.cmd(0); a.button("More"); a.see("f-more"); a.keys("{ESC}")
    a.button("Mark it lost") if False else None
    print(a.texts())
def lostmark():
    drivesel("Red"); a.button("Drives"); a.see("g-drives"); a.keys("{ESC}"); a.clear()
    for w in a.win.menu().items(): pass
    print([x for x in a.menus().splitlines() if "ost" in x])
for f in(damage,damaged_restore,repair,older,older2,wiped,dead,lostmark): 
    step(f)
    try: a.clear()
    except Exception as e: print(e)
a.kill()
