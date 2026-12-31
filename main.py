from w import *
mk()
a=None
@step("start, new database")
def _():
    global a
    a=A(None); a.snap("start")
    a.button("New database"); time.sleep(1); 
    w=a.tops()[-1]; print(a.texts(w)); a.shot("newdb")
    lb=a.texts(w)
    for f in (DOC,PIC):
        if str(f) in lb: continue
        a.press(a.tops()[-1],"Add a folder"); folder_dialog(a,str(f))
    print(a.texts(a.tops()[-1])); a.shot("newdb2")
    a.press(a.tops()[-1],"Next"); time.sleep(1.5)
    w=a.tops()[-1]; print(a.text(w)); a.shot("savedlg")
    e=[c for c in w.descendants(class_name="Edit") if c.is_visible()]
    print([x.window_text() for x in e])
    a.press(w,"Save"); time.sleep(1)
    a.drain(("OK","Close"),tag="after-new"); a.snap("after-new")
@step("plug first drive")
def _():
    global R
    R=Drive("Red",mb=1500); 
    a.drain(("Set it up as a backup drive","Set up drive","Back up now","OK","Close","Not now"),tag="red"); a.snap("red"); check([R],[DOC,PIC]); print([x for x in tree(R.root) if "Documents" not in x and "Pictures" not in x])
@step("eject and second drive")
def _():
    global B
    for l in ("Eject",):
        try: a.button(l)
        except Exception as e: print(e)
    a.drain(("OK","Close","Eject"),tag="eject"); a.snap("ejected")
    try: R.unplug()
    except Exception as e: print("unplug",e)
    a.drain(("OK","Close"),tag="unplug")
    B=Drive("Blue",fs="exfat",mb=1500)
    a.drain(("Set it up as a backup drive","Set up drive","Back up now","OK","Close","Not now"),tag="blue"); a.snap("blue"); check([B],[DOC,PIC])
@step("close; two weeks; edits")
def _():
    global a
    a.close(); print("exit",a.p.poll()); B.unplug(); days(14)
    (DOC/"Letters/doc 000.txt").write_text("edited letter\n"*50); (DOC/"Taxes/doc 003.txt").unlink()
    shutil.move(str(DOC/"School/Anna"),str(DOC/"Anna school")); os.rename(PIC/"Birthday/IMG_0001.jpg",PIC/"Birthday/cake.jpg")
    (PIC/"Phone").mkdir()
    for i in range(40): (PIC/f"Phone/P{i}.jpg").write_bytes(b"\xff\xd8\xff\xe0"+random.randbytes(200000))
    db=[p for p in H.rglob("*.brodalf")]; print(db)
    a=A(db[0] if db else None); a.drain(("OK","Close"),tag="wk2"); a.snap("wk2-open")
    R.plug(); a.drain(("Back up","OK","Close"),tag="wk2red"); a.snap("wk2-red")
    try: a.button("Back up")
    except Exception as e: print(e)
    time.sleep(1); a.shot("backup-menu"); a.keys("{DOWN}{ENTER}"); a.drain(("Back up","OK","Close"),tag="wk2bk"); a.snap("wk2-after"); check([R],[DOC,PIC])
@step("restore tab")
def _():
    a.keys("^6"); time.sleep(1); a.snap("restore-tab",60)
    a.keys("^1"); time.sleep(1); print(a.texts()[:9000])
    a.close()
