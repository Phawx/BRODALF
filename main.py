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
def recover(a_tag, answers, dests):
    a=App(None,wait=4)
    if modal(a): a.keys("{ESC}")
    it=[x for x in a.win.menu().items()[0].sub_menu().items() if "ecover" in x.text()][0]; a.win.post_message(0x111,it.item_id(),0); time.sleep(3)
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
@step
def newpc_home():
    fresh(); global OLD,OLDP; OLD=tree(DOC); OLDP=tree(PIC); D=setup("Red"); S['D']=D; fresh_all()
    a=recover("home",["Recover it","Recover","Restore it from","Back where it was","OK"],[]); cmp(OLD,tree(DOC),"Work home"); cmp(OLDP,tree(PIC),"Family home"); a.close()
@step
def newpc_other():
    fresh_all(); Path("C:/Restored").mkdir()
    a=recover("other",["Recover it","Recover","Restore it from","Into another folder","Back it up from here","OK"],["C:\\Restored","C:\\Restored"]); print(os.listdir("C:/Restored")); cmp(OLD,tree("C:/Restored/Work"),"Work own folder"); cmp(OLDP,tree("C:/Restored/Family"),"Family own folder"); a.close()
    for d in S['D'].values(): d.delete()
def fresh_all():
    for p in(DOC,PIC): shutil.rmtree(p,ignore_errors=True)
    for p in (U/"Documents").glob("family*"): p.unlink()
    shutil.rmtree(U/"AppData"/"Local"/"BRODALF",ignore_errors=True); ps("Remove-Item -Recurse HKCU:\\Software\\BRODALF -ErrorAction SilentlyContinue")
@step
def names():
    fresh(); D=S['D']=setup("Red","Blue","Green",mb=700); a=S['a']=App(DB,wait=6); idle(a); esc(a); click_tree(a,"2024"); snap(a,"names"); 
    e=[c for c in a.win.descendants(class_name="Edit") if c.control_id()==114][0]; e.click_input(); a.keys("invoice 2023"); time.sleep(1.5); snap(a,"search"); a.keys("{TAB}"); f=ctypes.windll.user32.GetForegroundWindow(); 
    import win32process
    ti=win32gui.GetForegroundWindow(); P("focus after tab:",a.win.get_focus().class_name(),a.win.get_focus().control_id())
    click_tree(a,"2025"); time.sleep(.5); snap(a,"search-click"); l=flist(a); P("rows",l.item_count(),[l.get_item(i,0).text() for i in range(3)],"search box",repr(e.window_text()))
    e.click_input(); a.keys("invoice 2023"); time.sleep(1.2); click_tree(a,"2025"); time.sleep(.5); snap(a,"search-click-same"); P("search box",repr(e.window_text()))
    l=flist(a); l.set_focus(); a.keys("{HOME}{DOWN 3}"); snap(a,"list-keys"); a.keys("rech"); time.sleep(.5); P("typed rech:",[l.get_item(i,0).text() for i in range(l.item_count()) if l.get_item(i,0).is_selected()] if hasattr(l.get_item(0,0),"is_selected") else l.get_selected_count()); snap(a,"list-typed")
@step
def deleted():
    a=S['a']; esc(a); keep=tree(DOC/"2023"); shutil.rmtree(DOC/"2023"/"Rechnungen & Belege"); a.button("Scan now"); show(a,"del-scan"); esc(a)
    it=[x for x in a.win.menu().items()[1].sub_menu().items() if "Deleted" in x.text().replace("&","")][0]; a.win.post_message(0x111,it.item_id(),0); time.sleep(1.5); snap(a,"del-list",True)
    d=modal(a)[0]; l=[x for x in d.descendants(class_name="SysListView32")][0]; l.set_focus(); a.keys("^a"); time.sleep(.5); P("selected with Ctrl+A",l.get_selected_count(),"of",l.item_count()); snap(a,"del-ctrla",True); press(a,"Restore selected"); time.sleep(1); snap(a,"del-where",True); esc(a)
    a.win.post_message(0x111,it.item_id(),0); time.sleep(1.5); press(a,"Restore all"); time.sleep(1); snap(a,"del-all-where",True); press(a,"Put them back"); show(a,"del-end"); cmp(keep,tree(DOC/"2023"),"2023 after restore all")
@step
def full():
    a=S['a']; esc(a); D=S['D']; D["Blue"].unplug(); D["Green"].unplug(); D["Red"].unplug(); time.sleep(4); a.close()
    for i in range(300): mk(PIC/"Film"/f"clip{i:03d}.mov",1_500_000)
    D["Big"]=Drive("Big",mb=1800); cli("scan",DB,quiet=True); cli("drive",DB,D["Big"].root,"Big",quiet=True); cli("backup",DB,D["Big"].root); D["Big2"]=Drive("Big2",mb=1800); cli("drive",DB,D["Big2"].root,"Big2",quiet=True); D["Big2"].unplug(); D["Big"].unplug()
    D["Red"].plug(); cli("backup",DB,D["Red"].root); a=S['a']=App(DB,wait=6); show(a,"full")
    D["Red"].unplug(); D["Big2"].plug(); time.sleep(5); esc(a); a.close(); cli("backup",DB,D["Big2"].root); mk(DOC/"one new file.docx"); cli("scan",DB,quiet=True); cli("backup",DB,D["Big2"].root)
    a=App(DB,wait=6); show(a,"one-short"); a.close()
    for d in D.values(): d.delete()
@step
def bigfolder():
    B=Path("C:/BigHome"); 
    for i in range(50000):
        if i==0: (B/"onefolder").mkdir(parents=True); (B/"tree").mkdir()
        (B/"onefolder"/f"IMG_{i:05d}.jpg").write_bytes(b"%d"%i*50)
    fresh_all(); db=Path("C:/big.brodalf"); cli("new",db,B); cli("scan",db); R=Drive("Red",mb=3000); cli("drive",db,R.root,"Red",quiet=True)
    a=App(db,wait=5); idle(a); esc(a); w=Watch(a); click_tree(a,"onefolder"); time.sleep(3); w.end("open folder of 50000"); snap(a,"big")
    w=Watch(a); big(a); idle(a,t=500,quiet=4); w.end("backup with it open"); snap(a,"big-backed"); esc(a)
    w=Watch(a); R.unplug(); time.sleep(6); w.end("drive unplugged"); w=Watch(a); R.plug(); time.sleep(8); w.end("plugged"); w=Watch(a); l=flist(a); h=l.get_header_control() if hasattr(l,"get_header_control") else None
    a.button("Scan now"); time.sleep(5); w.end("scan"); snap(a,"big-end"); a.close(); R.delete()
