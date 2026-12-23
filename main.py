from c1lib import *
files(); DB=U/"Documents"/"family.brodalf"
cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
R=Drive("Red",mb=1500); B=Drive("Blue",mb=1500)
cli("drive",DB,R.root,"Red","--location","shelf"); cli("backup",DB,R.root,quiet=True); R.unplug(); OLD=tree(DOC)
shift(20); (DOC/"thesis.docx").write_bytes(b"newer"*9000); mk(DOC/"2025"/"brand new.docx"); os.remove(DOC/"2023"/"Bericht über Ärger 02.docx"); (DOC/"2024"/"Bericht über Ärger 10.docx").rename(DOC/"2024"/"moved.docx")
cli("scan",DB,quiet=True); cli("drive",DB,B.root,"Blue"); cli("backup",DB,B.root); B.unplug(); NEW=tree(DOC); NEWP=tree(PIC)
shift(1)
# PC is gone
os.remove(DB); shutil.rmtree(DOC); shutil.rmtree(PIC); shutil.rmtree(U/"AppData"/"Local"/"BRODALF",ignore_errors=True); ps("Remove-Item -Recurse HKCU:\\Software\\BRODALF -ErrorAction SilentlyContinue")
S={}
def walk(a,tag,prefs,n=8,dlgpath=None):
    """answers dialogs by preference list until none is left"""
    for i in range(n):
        idle(a,quiet=2.5)
        ms=modal(a)
        if not ms: break
        snap(a,f"{tag}-{i}",True)
        ts=[t for d in ms for c,t in bt(d)]
        fd=[d for d in ms if isfile(d)]
        if fd:
            title=fd[0].window_text(); P("file dialog",title)
            if "database" in title: S["nd"]=S.get("nd",0)+1; filedlg(a,U/"Documents"/f"family{S['nd']}.brodalf")
            else: S["nf"]=S.get("nf",0)+1; last=S.get("lastroot",""); filedlg(a,U/"Pictures" if "Family" in last else U/"Documents")
            continue
        for d in ms:
            try:
                tx=" ".join(x.window_text() for x in a.uia(d).descendants() if x.element_info.control_type=="Text")
                if "Family" in tx: S["lastroot"]="Family"
                elif "Work" in tx: S["lastroot"]="Work"
            except Exception: pass
        for x in prefs:
            if any(t.startswith(x) for t in ts): ans(a,x,wait=2,must=False); break
        else: P("no preferred button in",ts); break
@step
def recover():
    R.plug(); a=S['a']=App(None,wait=4); snap(a,"newpc-start",True); print(a.texts()[:2500])
    if modal(a): a.keys("{ESC}")
    it=[x for x in a.win.menu().items()[0].sub_menu().items() if "ecover" in x.text()][0]; a.win.post_message(0x111,it.item_id(),0); time.sleep(3)
    DB2=U/"Documents"/"family.brodalf"
    t=time.time(); snap(a,"rec-q",True); ans(a,"Recover it",wait=5,must=False); t=time.time()
    while time.time()-t<60 and not any(isfile(d) for d in modal(a)): time.sleep(.3)
    P("file dialog came after",round(time.time()-t,1))
    walk(a,"rec",["Recover","Open","Use","Yes","Save","OK"],n=4,dlgpath=DB2); snap(a,"rec-after",True); print(a.texts()[:5000]); print(log(a)[-3000:])
a=S.get('a')
@step
def rootsback():
    walk(a,"roots",["Restore","Put","OK","Continue"],n=7,dlgpath=DOC.parent); snap(a,"roots-end",True); print(a.texts()[:5000]); print(log(a)[-3000:])
    if DOC.exists(): cmp(OLD,tree(DOC),"after recover from red: docs old")
    for r in(U/"Documents",U/"Pictures"): print(r,os.listdir(r))
@step
def rest2():
    if DOC.exists() and len(tree(DOC))>50: return
    a.keys("{ESC}"); a.keys("^6"); time.sleep(1); snap(a,"resttab",True); print(a.texts()[:4000])
    for t in[t for c,t in bt(a.win)]:
        if t.startswith("Restore everything"): a.button(t); break
    walk(a,"r2",["Restore","Put","OK","Continue"],n=7,dlgpath=U/"back"); print(log(a)[-2000:])
@step
def workolder():
    P("person edits a file on new pc"); 
    if DOC.exists(): (DOC/"thesis.docx").write_bytes(b"edited on new pc"*4000); mk(DOC/"made on new pc.docx")
    a.button("Scan now"); idle(a); snap(a,"np-scan",True)
@step
def newer():
    for _ in range(3):
        if modal(a): a.keys("{ESC}"); time.sleep(.5)
    B.plug(); time.sleep(8); snap(a,"blue-in",True); print(a.texts()[:5000]); 
    walk(a,"newer",["Recover","Open the newer","Use","Yes","Save","OK"],n=5,dlgpath=U/"Documents"/"family2.brodalf"); snap(a,"newer-end",True); print(a.texts()[:5000]); print(log(a)[-3500:])
@step
def upto():
    ts=[t for c,t in bt(a.win)]; P(ts)
    for t in ts:
        if t.startswith("Bring them"): a.button(t); break
    time.sleep(1); walk(a,"bring",["Bring","Restore","Continue","OK","Yes"],n=6,dlgpath=DOC.parent); snap(a,"bring-end",True); print(a.texts()[:4000]); print(log(a)[-3000:])
    if DOC.exists(): cmp(NEW,tree(DOC),"docs vs newest")
    if PIC.exists(): cmp(NEWP,tree(PIC),"pics vs newest")
    a.button("Scan now"); walk(a,"final",["OK","Close","Not now"],n=4); snap(a,"final"); print(a.texts()[:4000]); a.close()
for d in(R,B): d.delete()
