from jlib import *
mkfiles(); G={}; DB=HOME/"Desktop"/"Home.brodalf"
cli("new",DB,DOC,PIC); cli("scan",DB)
red=Drive("Red",mb=1300); blue=Drive("Blue",fs="exfat",mb=1300)
cli("drive",DB,red.root,"Red USB"); cli("backup",DB,"Red USB")
blue.unplug()
@step("open")
def _():
    start(DB); idle(); dump("open"); print("LOG",log())
    for i in range(1,7): tab(i); dump(f"tab{i}")
    tab(1)
@step("plug unknown blue")
def _():
    blue.plug(); time.sleep(5); dump("blue-plugged")
@step("set it up")
def _():
    if dlgs(): 
        for t in ("Set it up as a backup drive","Set it up","Set up"):
            try: click(t); break
            except Exception as e: say(e)
    else:
        tab(3); click("Set up")
    time.sleep(2); dump("blue-setup1",main=False)
@step("set it up 2")
def _():
    for k in range(5):
        if popups():
            show_popup()
            for t,_,_ in popup_items():
                if blue.root[:2] in t: pick(t.replace("&","")); break
        d=dlgs()
        if not d: break
        tx=dtext(d[0])
        if "Set up drive" in tx: click("Set up drive")
        elif "Back up now" in tx: click("Back up now")
        else: say("??"); shot("unk"); break
        time.sleep(2); dump(f"blue-setup-{k}",main=False)
    idle(60); dump("blue-done"); compare(blue,"Blue"); compare(red,"Red"); print("LOG",log())
    if dlgs(): A[0].keys("{ESC}")
@step("day 2: change, new, rename, delete, then Scan now")
def _():
    wr(DOC/"Notes.txt","hello\nmore\n"); wr(DOC/"Budget 2026.xlsx",random.randbytes(81000))
    wr(DOC/"New/plan.docx",random.randbytes(30000)); os.rename(PIC/"Holiday/Café Zürich.jpg",PIC/"Holiday/Zurich 1.jpg")
    os.rename(DOC/"Taxes/2021",DOC/"Taxes/2021 done"); os.remove(DOC/"Letters/letter 005.txt"); os.remove(DOC/"Letters/letter 006.txt")
    click("Scan now"); time.sleep(1); idle(); dump("day2-scan"); print("LOG",log())
    tab(2); dump("day2-next")
@step("day2 dialogs")
def _():
    if dlgs(): A[0].keys("{ESC}"); time.sleep(1); dump("day2-afteresc")
@step("day2 backup menu")
def _():
    tab(1); click("Back up"); dump("day2-backupmenu",main=False)
    it=popup_items()
    t=[t for t,s,_ in it if "All" in t or "every" in t]
    if t: pick(t[0].replace("&",""))
    time.sleep(1); shot("day2-running"); idle(); dump("day2-done"); print("LOG",log())
    compare(blue,"Blue"); compare(red,"Red"); cli("status",DB); cli("need",DB)
@step("unplug red")
def _():
    if dlgs(): A[0].keys("{ESC}")
    red.unplug(); time.sleep(4); dump("red-out")
    tab(1); shot("red-out-files"); tab(3); shot("red-out-local")
@step("day3 only blue: changes; scan; big button")
def _():
    wr(DOC/"Notes.txt","hello\nmore\nday 3\n"); wr(DOC/"Letters/letter 200.txt","new")
    click("Scan now"); time.sleep(1); idle(); dump("day3-scan")
    if dlgs(): A[0].keys("{ESC}")
    click("Back up"); show_popup(); shot("day3-menu"); pick("Blue"); time.sleep(1); idle(); dump("day3-done")
    if dlgs(): A[0].keys("{ESC}")
    blue.unplug(); time.sleep(3); dump("both-out"); 
    for i in (1,2,3,6): tab(i); shot(f"both-out-tab{i}")
    click("Back up"); time.sleep(1); dump("both-out-backup",main=False); A[0].keys("{ESC}")
    click("Files at risk"); time.sleep(1); dump("both-out-risk",main=False); A[0].keys("{ESC}")
@step("red back")
def _():
    red.plug(); time.sleep(5); dump("red-back"); 
    if dlgs(): A[0].keys("{ESC}")
    click("Back up"); dump("red-back-menu",main=False); pick("Red"); time.sleep(1); idle(); dump("red-back-done"); compare(red,"Red")
    if dlgs(): A[0].keys("{ESC}")
@step("tiny drive")
def _():
    G['tiny']=t=Drive("Tiny",fs="fat32",mb=100); time.sleep(5); dump("tiny-plugged")
    if not dlgs(): tab(3); click("Set up")
    dump("tiny0",main=False)
    for k in range(6):
        if popups():
            for x,_,_ in popup_items():
                if t.root[:2] in x: pick(x.replace("&","")); break
        d=dlgs()
        if not d: break
        tx=dtext(d[0])
        for b in ("Set it up as a backup drive","Set up drive","Back up now","Set it up","Continue","OK"):
            if b in tx: click(b); break
        else: break
        time.sleep(2); dump(f"tiny-{k}",main=False)
    idle(); dump("tiny-done"); print("LOG",log())
    if dlgs(): A[0].keys("{ESC}")
    tab(3); dump("tiny-local"); click("Back up"); dump("tiny-menu",main=False); A[0].keys("{ESC}")
@step("close reopen")
def _():
    A[0].close(); say("closed", A[0].alive()); start(None); time.sleep(3); dump("reopen"); idle(); dump("reopen2"); print("LOG",log()); A[0].close()
