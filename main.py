from common import *
import threading, ctypes
def flist(a,i=129): return [x for x in a.win.descendants(class_name="SysListView32") if x.is_visible() and x.control_id()==i][0]
class Watch:
    """longest time the window did not answer"""
    def __init__(s,a): s.h=a.win.handle; s.on=True; s.w=[]; s.t=threading.Thread(target=s.run,daemon=True); s.t.start()
    def run(s):
        r=ctypes.c_size_t()
        while s.on:
            t=time.time(); ctypes.windll.user32.SendMessageTimeoutW(s.h,0,0,0,0,8000,ctypes.byref(r)); d=time.time()-t
            if d>.25: s.w.append((round(t-T0,1),round(d,2)))
            time.sleep(.03)
    def end(s,msg): s.on=False; s.t.join(9); P("WATCH",msg,"longest",max([d for _,d in s.w] or [0]),s.w)
def fresh_all():
    for p in(DOC,PIC): shutil.rmtree(p,ignore_errors=True)
    for p in (U/"Documents").glob("family*"): p.unlink()
    shutil.rmtree(U/"AppData"/"Local"/"BRODALF",ignore_errors=True); ps("Remove-Item -Recurse HKCU:\\Software\\BRODALF -ErrorAction SilentlyContinue"); setlang(LANG) if LANG else 0
def recover(a_tag, answers, dests):
    a=App(None,wait=4)
    if modal(a): a.keys("{ESC}")
    it=[x for x in a.win.menu().items()[0].sub_menu().items() if any(y in x.text().replace("&","") for y in ("ecover the database","zurückholen","ecuperar la base"))][0]; a.win.post_message(0x111,it.item_id(),0); time.sleep(3)
    for i in range(14):
        idle(a,quiet=3); ms=modal(a)
        if not ms: break
        snap(a,f"{a_tag}-{i}",True)
        if any(isfile(d) for d in ms):
            t=[d.window_text() for d in ms if isfile(d)][0]
            filedlg(a, (U/"Documents"/"family2.brodalf") if "database" in t else dests.pop(0)); continue
        for x in answers:
            if press(a,x,wait=.6,must=False): break
        else: P("nothing to press"); break
    show(a,a_tag+"-end"); print(log(a)[-2500:]); return a
def newpc_home():
    fresh(); global OLD,OLDP; OLD=tree(DOC); OLDP=tree(PIC); D=setup("Red"); S['D']=D; fresh_all()
    a=recover("home",["Recover it","Recover","Restore it from","Back where it was","OK"],[]); cmp(OLD,tree(DOC),"Work home"); cmp(OLDP,tree(PIC),"Family home"); a.close()
def newpc_other():
    fresh_all(); Path("C:/Restored").mkdir()
    a=recover("other",["Recover it","Recover","Restore it from","Into another folder","Back it up from here","OK"],["C:\\Restored","C:\\Restored"]); print(os.listdir("C:/Restored")); cmp(OLD,tree("C:/Restored/Work"),"Work own folder"); cmp(OLDP,tree("C:/Restored/Family"),"Family own folder"); a.close()
    for d in S['D'].values(): d.delete()


def lang_run(l):
    import common; common.LANG=l; common.setlang(l)
    fresh(); D=setup("Red","Blue"); D["Blue"].unplug(); lock(DOC); a=App(DB,wait=6); snap(a,l+"-pc-start",True); press(a,"Unplug"); show(a,l+"-pc-unplugged"); esc(a); D["Red"].unplug(); time.sleep(4); show(a,l+"-pc-out"); big(a); snap(a,l+"-clean-ask",True); press(a,"This PC is clean"); show(a,l+"-pc-clean")
    D["Red"].plug(); time.sleep(6); show(a,l+"-red-in"); esc(a); big(a); snap(a,l+"-place",True); press(a,"Into a new folder"); time.sleep(1); show(a,l+"-restored"); press(a,"Restore",wait=2,must=False); show(a,l+"-restored2"); press(a,"Back it up from here",wait=4,must=False); show(a,l+"-end"); esc(a); a.close()
    for d in D.values(): d.delete()
    fresh(); D=setup("Red"); lock(DOC,rename=False); a=App(DB,wait=6); show(a,l+"-mass"); esc(a); big(a); snap(a,l+"-review",True); esc(a); a.close(); D["Red"].delete()
    fresh(); D=setup("Red","Blue"); lock(Path(D["Blue"].root)/"BRODALF"); a=App(DB,wait=6); show(a,l+"-hit"); esc(a); a.close()
    for d in D.values(): d.delete()
    fresh(); D=setup("Red"); fresh_all(); a=recover(l+"-home",["Recover it","Recover","Restore it from","Back where it was","OK"],[]); a.close(); D["Red"].delete()
    fresh(); D=setup("Red"); shutil.rmtree(DOC); a=App(DB,wait=6); show(a,l+"-missing"); big(a); snap(a,l+"-missing-ask",True); esc(a); a.close(); D["Red"].delete()
@step
def hitstart():
    fresh(); D=setup("Red","Blue"); lock(Path(D["Blue"].root)/"BRODALF"); a=App(DB,wait=6); show(a,"hs-start"); esc(a); a.button("Check drive"); time.sleep(1); a.keys("{DOWN}{ENTER}"); time.sleep(1.5); snap(a,"hs-check-gated",True); esc(a)
    for d in D.values(): d.unplug()
    time.sleep(4); esc(a); show(a,"hs-out"); big(a); press(a,"This PC is clean"); show(a,"hs-clean-away"); D["Red"].plug(); time.sleep(6); show(a,"hs-red-in"); esc(a); show(a,"hs-red-in2"); a.close()
    for d in D.values(): d.delete()
@step
def hitcheck():
    """replaced under its nose: the check itself finds it"""
    fresh(); D=setup("Red","Blue"); a=App(DB,wait=6); idle(a); esc(a); lock(Path(D["Blue"].root)/"BRODALF",rename=False); a.button("Check drive"); time.sleep(1); snap(a,"hc-menu"); a.keys("{DOWN}{ENTER}"); time.sleep(1.5); snap(a,"hc-ask",True); a.keys("{ENTER}"); show(a,"hc-done"); esc(a); show(a,"hc-done2"); print(log(a)[-1500:]); a.close()
    for d in D.values(): d.delete()
@step
def tworoots():
    fresh(); D=setup("Red"); (DOC.parent/"Elsewhere").mkdir(exist_ok=True); shutil.rmtree(DOC); shutil.rmtree(PIC); a=App(DB,wait=6); show(a,"two-start"); big(a); time.sleep(1); snap(a,"two-pressed",True); esc(a); a.close(); D["Red"].delete()
@step
def unfinished():
    fresh(); OLD=tree(DOC); cli("new",DB,DOC,quiet=True); cli("scan",DB,quiet=True); A=Drive("Part1",mb=1500); cli("drive",DB,A.root,"Part1",quiet=True); cli("backup",DB,A.root,quiet=True)
    for i in range(40): mk(DOC/"New"/f"later{i}.txt",3000)
    OLD=tree(DOC); cli("scan",DB,quiet=True); A.unplug(); B=Drive("Part2",mb=1500); cli("drive",DB,B.root,"Part2",quiet=True); cli("backup",DB,B.root,quiet=True)
    # the old files of Part2 are lost to a wiped folder: so that both drives are needed
    n=0
    for p in list((Path(B.root)/"BRODALF").rglob("*")):
        if p.is_file() and not p.name.startswith("later") and ".brodalf" not in p.name and p.suffix in(".docx",".pdf",".jpg",".xlsx"): p.unlink(); n+=1
    cli("verify",DB,"Part2",quiet=True); P("lost on Part2",n); shutil.rmtree(DOC)
    a=App(DB,wait=6); show(a,"un-start"); big(a); time.sleep(1); snap(a,"un-where",True); press(a,"Restore"); time.sleep(1); snap(a,"un-place",True); press(a,"Back where",wait=4,must=False); time.sleep(1); press(a,"Restore 42"); show(a,"un-first"); esc(a); show(a,"un-first2"); a.button("Scan now"); show(a,"un-scanned"); esc(a)
    A.plug(); time.sleep(6); esc(a); show(a,"un-both"); big(a); time.sleep(1); snap(a,"un-continue",True); press(a,"Continue",wait=4,must=False); press(a,"Restore",wait=4,must=False); show(a,"un-end"); esc(a); show(a,"un-end2"); cmp(OLD,tree(DOC),"after continue"); print(log(a)[-3000:]); a.close(); A.delete(); B.delete()
@step
def german():
    lang_run("de")
@step
def spanish(): lang_run("es")
