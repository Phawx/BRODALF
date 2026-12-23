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
def words(a):
    t=""
    for d in modal(a):
        if isfile(d): continue
        try: t+=" ".join(x.window_text() for x in a.uia(d).descendants() if x.element_info.control_type=="Text")
        except Exception: pass
    return t
def walk(a,tag,prefs,n=10):
    for i in range(n):
        idle(a,quiet=3)
        ms=modal(a)
        if not ms: break
        snap(a,f"{tag}-{i}",True)
        fd=[d for d in ms if isfile(d)]
        if fd:
            title=fd[0].window_text()
            if "database" in title: S["nd"]=S.get("nd",0)+1; filedlg(a,U/"Documents"/f"family{S['nd']}.brodalf")
            else: filedlg(a,S["dest"][S.get("root","Work")])
            continue
        w=words(a)
        if '"Family"' in w: S["root"]="Family"
        elif '"Work"' in w: S["root"]="Work"
        ts=[t for d in ms for c,t in bt(d)]
        for x in prefs:
            if any(t.startswith(x) for t in ts): ans(a,x,wait=2,must=False); break
        else: P("no preferred button in",ts); break
def recover(tag):
    a=S['a']=App(None,wait=4); snap(a,tag+"-start",True); main(a)
    if modal(a): a.keys("{ESC}")
    it=[x for x in a.win.menu().items()[0].sub_menu().items() if "ecover" in x.text()][0]; a.win.post_message(0x111,it.item_id(),0); time.sleep(3)
    walk(a,tag+"-rec",["Recover it","Recover","Restore it from","Back it up from here","OK","Close"]); snap(a,tag+"-rec-after",True); main(a); print(log(a)[-3000:])
def wipe():
    for p in(DOC,PIC): shutil.rmtree(p,ignore_errors=True)
    for p in (U/"Documents").glob("family*"): p.unlink()
    shutil.rmtree(U/"AppData"/"Local"/"BRODALF",ignore_errors=True); ps("Remove-Item -Recurse HKCU:\\Software\\BRODALF -ErrorAction SilentlyContinue")
@step
def careful():
    wipe(); R.plug(); DOC.mkdir(parents=True); PIC.mkdir(parents=True); S["dest"]={"Work":DOC,"Family":PIC}
    recover("care"); a=S['a']; cmp(OLD,tree(DOC),"docs from the older drive"); cmp(NEWP,tree(PIC),"pics")
@step
def workolder():
    a=S['a']; P("person works on the older files"); (DOC/"2024"/"Bericht über Ärger 20.docx").write_bytes(b"edited on new pc"*4000); mk(DOC/"made on new pc.docx")
    a.button("Scan now"); walk(a,"np-scan",["OK","Close"]); snap(a,"np-scan",True)
    bs=[t for c,t in bt(a.win) if t.startswith("Back up to Red")]; P(bs); a.button(bs[0]); walk(a,"np-backup",["OK","Close","Not now"]); snap(a,"np-backed",True); main(a); covered(DOC,R.root,"red after work on new pc"); R.unplug(); time.sleep(4); print(cli("status",DB.parent/"family1.brodalf")[0])
@step
def newer():
    a=S['a']; B.plug(); time.sleep(8); walk(a,"newer",["Recover from","Recover","Bring them","Yes","OK"]); snap(a,"newer-end",True); main(a); print(log(a)[-3500:])
@step
def upto0():
    a=S['a']; R.plug(); time.sleep(8); snap(a,"red-again",True); main(a); print(log(a)[-1500:])
    if modal(a): walk(a,"redagain",["Keep the open","Not now","OK"])
@step
def upto():
    a=S['a']; ts=[t for c,t in bt(a.win)]; P(ts)
    for t in ts:
        if t.startswith("Bring them"): a.button(t); break
    time.sleep(1); walk(a,"bring",["Bring","Restore","Continue","OK","Yes"]); snap(a,"bring-end",True); main(a); print(log(a)[-3000:])
    cmp(NEW,tree(DOC),"docs vs newest"); cmp(NEWP,tree(PIC),"pics vs newest"); print(os.listdir(DOC))
    a.button("Scan now"); walk(a,"final",["OK","Close","Not now"]); snap(a,"final"); main(a)
    bs=[t for c,t in bt(a.win) if t.startswith("Back up to")]; P(bs)
    if bs: a.button(bs[0]); walk(a,"finalb",["OK","Close","Not now"]); main(a); snap(a,"final-backed")
    rd=[t for c,t in bt(a.win) if t.startswith("Back up to")]
    a.keys("^3"); time.sleep(1); snap(a,"final-local"); lnames(a); cli("at-risk",DB.parent/"family2.brodalf")
    a.close(); cli("need",DB.parent/"family2.brodalf"); cli("versions",DB.parent/"family2.brodalf","Work","made on new pc.docx")
    a=S['a']=App(DB.parent/"family2.brodalf",wait=6); walk(a,"reopen",["Keep the open","Not now","OK"]); snap(a,"reopened",True); main(a); a.close()
for d in(R,B): d.delete()
