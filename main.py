from c1lib import *
import sys
LANG=os.environ.get("M2LANG","")
S={}
def esc(a,n=4):
    for _ in range(n):
        if modal(a): a.keys("{ESC}"); time.sleep(.6)
def links(a):
    """the command links and buttons of the front dialog, by UI Automation"""
    r=[]
    for d in modal(a):
        try:
            for x in a.uia(d).descendants():
                if x.element_info.control_type=="Button" and x.window_text(): r.append(x)
        except Exception as e: print("uia",e)
    return r
def press(a,text,wait=10,must=True):
    end=time.time()+wait
    while time.time()<end:
        for x in links(a):
            if x.window_text().replace("&","").startswith(text):
                P("press link",repr(x.window_text()[:80])); 
                try: x.invoke()
                except Exception:
                    try: x.click_input()
                    except Exception as e: print(e)
                time.sleep(1); return True
        if ans(a,text,wait=.1,must=False): return True
        time.sleep(.4)
    if must: P("NO LINK",text,[x.window_text() for x in links(a)]); dump(a)
    return False
def show(a,tag):
    idle(a,quiet=2.5); snap(a,tag,True); main(a)
def big(a):
    b=[c for c in a.win.descendants(class_name="Button") if c.control_id()==125 and c.is_visible()]
    if not b: P("no big button"); return ""
    t=b[0].window_text(); P("BIG BUTTON",repr(t)); win32gui.PostMessage(b[0].handle,win32con.BM_CLICK,0,0); time.sleep(1.3); return t
def click_tree(a,name):
    from pywinauto import mouse
    t=a.win.descendants(class_name="SysTreeView32")[0]; r=t.rectangle()
    def go(n):
        if n.text().startswith(name): return n
        for c in n.children():
            x=go(c)
            if x: return x
    for root in t.roots():
        n=go(root)
        if n: n.ensure_visible(); c=n.client_rect(); mouse.click(coords=(r.left+c.left+15,r.top+(c.top+c.bottom)//2+2)); time.sleep(.7); return
def lock(root,exts=(".docx",".pdf",".jpg",".xlsx",".txt"),rename=True):
    n=0
    for p in list(Path(root).rglob("*")):
        if p.is_file() and p.suffix.lower() in exts and "READ ME" not in p.name:
            p.write_bytes(rnd.randbytes(p.stat().st_size+64)); n+=1
            if rename: p.rename(str(p)+".locked")
    P("encrypted",n,"in",root)
def fresh():
    shutil.rmtree(DOC,ignore_errors=True); shutil.rmtree(PIC,ignore_errors=True)
    for p in (U/"Documents").glob("family*"): p.unlink()
    shutil.rmtree(U/"AppData"/"Local"/"BRODALF",ignore_errors=True); ps("Remove-Item -Recurse HKCU:\\Software\\BRODALF -ErrorAction SilentlyContinue")
    files()
DB=U/"Documents"/"family.brodalf"
def setup(*names,mb=1500):
    D={}
    cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
    for n in names:
        D[n]=Drive(n,mb=mb); cli("drive",DB,D[n].root,n,"--location","shelf "+n,quiet=True); cli("backup",DB,D[n].root,quiet=True)
    return D
@step
def hitdrive():
    fresh(); D=setup("Red","Blue"); lock(Path(D["Blue"].root)/"BRODALF")
    a=App(DB,wait=6); show(a,"hd-start"); press(a,"Unplug"); show(a,"hd-unplugged"); esc(a); show(a,"hd-after-eject")
    D["Blue"].unplug() if os.path.exists(D["Blue"].root) else None
    D["Red"].unplug() if os.path.exists(D["Red"].root) else None
    time.sleep(4); show(a,"hd-out")
    D["Red"].plug(); time.sleep(6); show(a,"hd-red-in-too-early"); esc(a); D["Red"].unplug(); time.sleep(4); show(a,"hd-out2")
    big(a); snap(a,"hd-clean-ask",True); press(a,"This PC is clean"); show(a,"hd-clean")
    D["Blue"].plug(); time.sleep(6); show(a,"hd-blue-back"); esc(a); show(a,"hd-blue-back2"); big(a); show(a,"hd-checked"); esc(a); show(a,"hd-checked2"); print(log(a)[-2500:])
    big(a); show(a,"hd-repaired"); esc(a); a.close()
    for d in D.values(): d.delete()
@step
def hitpc():
    fresh(); good=tree(DOC); D=setup("Red","Blue"); D["Blue"].unplug(); lock(DOC)
    a=App(DB,wait=6); show(a,"pc-start"); press(a,"Unplug"); show(a,"pc-unplugged"); esc(a)
    if os.path.exists(D["Red"].root): D["Red"].unplug()
    time.sleep(4); show(a,"pc-out"); big(a); press(a,"Not yet"); show(a,"pc-notyet"); big(a); press(a,"This PC is clean"); show(a,"pc-clean")
    D["Red"].plug(); time.sleep(6); show(a,"pc-red-in"); esc(a); big(a); snap(a,"pc-place",True); press(a,"Into a new folder"); time.sleep(1); show(a,"pc-restored"); press(a,"Restore",wait=2,must=False); show(a,"pc-restored2"); press(a,"Back it up from here",wait=4,must=False); show(a,"pc-end"); print(log(a)[-2500:])
    for p in DOC.parent.glob("Work*"): P(p, len(tree(p)))
    for p in DOC.parent.glob("Work (*"): cmp(good,tree(p),"restored beside")
    esc(a); a.close()
    for d in D.values(): d.delete()
@step
def mass():
    fresh(); D=setup("Red","Blue"); D["Blue"].unplug(); lock(DOC,rename=False)
    a=App(DB,wait=6); show(a,"mc-start"); esc(a); D["Red"].unplug(); time.sleep(4); show(a,"mc-out"); big(a); snap(a,"mc-review",True); esc(a)
    D["Red"].plug(); time.sleep(6); show(a,"mc-in"); esc(a); a.button("Back up"); time.sleep(1); snap(a,"mc-menu"); a.keys("{DOWN}{ENTER}"); time.sleep(2); idle(a); snap(a,"mc-backup-ask",True); esc(a)
    big(a); time.sleep(1); press(a,"Restore all of these"); snap(a,"mc-restore-clean",True); press(a,"This PC is clean"); time.sleep(1); snap(a,"mc-restore-to"); esc(a); esc(a); a.close()
    for d in D.values(): d.delete()
