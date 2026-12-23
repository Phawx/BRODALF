from c1lib import *
files(); SRC_D=tree(DOC); SRC_P=tree(PIC); P("files",len(SRC_D),len(SRC_P))
DB=U/"Documents"/"family.brodalf"
S={}
@step
def start():
    a=S['a']=App(None,wait=4); snap(a,"first-start",True); print(a.menus()); print(a.texts())
a=S['a']
@step
def newdb():
    cmd(a,0) 
    try: a.menu("File->New database...")
    except Exception as e: print("menu",e); a.keys("^n")
    time.sleep(1); snap(a,"newdb",True)
    ans(a,"Add"); snap(a,"newdb-add",True); filedlg(a,DOC); snap(a,"newdb-added",True)
    ans(a,"Add"); filedlg(a,PIC); snap(a,"newdb-added2",True)
@step
def newdb2():
    for b in("Next","OK","Create","Continue"):
        if ans(a,b,wait=2,must=False): break
    snap(a,"save-as",True); filedlg(a,DB); snap(a,"after-save",True); idle(a); snap(a,"scanned",True); print(a.texts()); print(log(a))
@step
def red():
    S['red']=Drive("Red WD",mb=1300); time.sleep(6); snap(a,"red-in",True)
    ans(a,"Set it up"); snap(a,"red-name",True); ans(a,"OK"); snap(a,"red-next",True); 
    ans(a,"Back up now",wait=5); time.sleep(1); snap(a,"red-backing"); idle(a); snap(a,"red-done",True); print(log(a)[-3000:]); print(a.texts()[:5000])
    covered(DOC,S['red'].root,"red doc"); covered(PIC,S['red'].root,"red pic")
@step
def red2():
    for i in range(4):
        m=modal(a)
        if not m: break
        dump(a); 
        for b in("OK","Not now","Close","Later","No"):
            if ans(a,b,wait=1,must=False): break
    snap(a,"red-after"); 
@step
def tabs():
    for i in range(1,7):
        a.win.set_focus(); a.keys(f"^{i}"); time.sleep(1); snap(a,f"tab{i}"); lnames(a)
@step
def blue():
    S['red'].unplug(); time.sleep(5); snap(a,"red-out",True)
    S['blue']=Drive("Blue",mb=1300); time.sleep(6); snap(a,"blue-in"); ans(a,"Set it up"); ans(a,"OK"); ans(a,"Back up now",wait=5); idle(a); snap(a,"blue-done",True); print(a.texts()[:5000])
    covered(DOC,S['blue'].root,"blue doc"); covered(PIC,S['blue'].root,"blue pic")
    for b in("Not now","OK","Close","Later"):
        if modal(a): ans(a,b,wait=1,must=False)
@step
def day2():
    shift(1); (DOC/"thesis.docx").write_bytes(b"v2"*40000); mk(DOC/"new note.txt"); os.rename(DOC/"2023"/"Bericht über Ärger 00.docx",DOC/"2023"/"renamed.docx"); os.remove(DOC/"2024"/"Bericht über Ärger 01.docx")
    snap(a,"day2-before"); a.button("Scan now"); idle(a); snap(a,"day2-scanned",True)
    for b in("OK","Close","Not now"): 
        if modal(a): ans(a,b,wait=1,must=False)
    snap(a,"day2-scanned2"); print(a.texts()[:5000]); print(log(a)[-2500:])
@step
def menus():
    print(a.menus())
@step
def settings():
    a.menu("Tools->Settings..."); snap(a,"settings",True); ans(a,"Cancel")
    a.menu("Help->What the file list shows"); snap(a,"legend"); ans(a,"OK",must=False,wait=2) or ans(a,"Close")
    a.menu("Help->About BRODALF"); snap(a,"about",True); ans(a,"OK",must=False,wait=2) or ans(a,"Close")
@step
def sheet():
    it=[x for x in a.win.menu().items()[0].sub_menu().items() if "sheet" in x.text()][0]; it.select(); time.sleep(1.5); snap(a,"sheet",True)
    if modal(a):
        try: filedlg(a,U/"Documents"/"sheet.html")
        except Exception as e: print(e)
    snap(a,"sheet2",True)
@step
def close():
    for i in range(3):
        if modal(a): ans(a,"OK",wait=1,must=False) or ans(a,"Close",wait=1,must=False) or ans(a,"Cancel",wait=1,must=False)
    a.close(); S['blue'].unplug()
    b=App(None,wait=5); snap(b,"second-start",True); 
    ans(b,"Open",wait=2,must=False); idle(b); snap(b,"second-start2",True)
for d in("red","blue"):
    if d in S: S[d].delete()
