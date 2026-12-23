from c1lib import *
files(); DB=U/"Documents"/"family.brodalf"; D={}; S={}
cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
for n in("Red","Blue"):
    D[n]=Drive(n,mb=1500); cli("drive",DB,D[n].root,n,"--location","shelf "+n,quiet=True); cli("backup",DB,D[n].root,quiet=True)
D["Blue"].unplug()
v1=(DOC/"thesis.docx").read_bytes()
def esc(a,n=4):
    for _ in range(n):
        if modal(a): a.keys("{ESC}"); time.sleep(.6)
def walk(a,tag,prefs,dest=None,n=9):
    for i in range(n):
        idle(a,quiet=2.5); ms=modal(a)
        if not ms: break
        snap(a,f"{tag}-{i}",True)
        if any(isfile(d) for d in ms):
            if dest: filedlg(a,dest); continue
            break
        ts=[t for d in ms for c,t in bt(d)]
        for x in prefs:
            if any(t.startswith(x) for t in ts): ans(a,x,wait=2,must=False); break
        else: P("no preferred button in",ts); break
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
def flist(a,i=129): return [x for x in a.win.descendants(class_name="SysListView32") if x.is_visible() and x.control_id()==i][0]
def pick(a,name,i=129,button="left"):
    l=flist(a,i)
    for r in range(l.item_count()):
        if l.get_item(r,0).text().startswith(name): l.get_item(r,0).ensure_visible(); l.get_item(r,0).click_input(button=button); time.sleep(.8); return True
    P("not in list",name,l.item_count())
@step
def older():
    shift(2); (DOC/"thesis.docx").write_bytes(b"second version"*5000); a=S['a']=App(DB,wait=6); idle(a); esc(a)
    a.button("Back up to Red"); walk(a,"b1",["OK","Close","Not now"]); a.keys("^1"); click_tree(a,"Work"); pick(a,"thesis"); snap(a,"thesis"); lnames(a)
    l=flist(a,104)
    for r in range(l.item_count()): 
        if "ersion 1" in " ".join(l.get_item(r,c).text() for c in range(2)): l.get_item(r,1).click_input(button="right"); time.sleep(.8); break
    snap(a,"version-menu"); a.keys("r"); Path("C:/old1").mkdir(exist_ok=True); walk(a,"old",["Restore","OK"],dest="C:\\old1"); snap(a,"old-end"); P("old version restored right:",[ (str(p),p.read_bytes()==v1) for p in Path("C:/old1").rglob("*") if p.is_file()]); print(log(a)[-900:])
@step
def single():
    a=S['a']; esc(a); a.keys("^1"); click_tree(a,"2024"); pick(a,"Bericht über Ärger 05"); a.button("Restore"); Path("C:/one").mkdir(exist_ok=True); walk(a,"one",["Restore what","Restore Bericht","Restore","OK"],dest="C:\\one"); snap(a,"one-end"); print([str(p) for p in Path("C:/one").rglob("*")]); print(log(a)[-600:])
@step
def deleted():
    a=S['a']; esc(a); keep=tree(DOC/"2023"); shutil.rmtree(DOC/"2023"/"Rechnungen & Belege"); (DOC/"2024"/"Bericht über Ärger 07.docx").unlink()
    a.button("Scan now"); walk(a,"del-scan",["Show","Deleted","OK"]); snap(a,"del-after",True); main(a); esc(a)
    it=[x for x in a.win.menu().items()[1].sub_menu().items() if "Deleted" in x.text().replace("&","")][0]; a.win.post_message(0x111,it.item_id(),0); time.sleep(1.5); snap(a,"del-list",True); lnames(a); esc(a)
    a.keys("^6"); time.sleep(.7); a.button("Restore deleted files"); walk(a,"del-rest",["Put","Restore","OK","Yes"],dest="C:\\one"); snap(a,"del-end"); print(log(a)[-900:]); cmp(keep,tree(DOC/"2023"),"2023 after restoring deleted"); a.button("Scan now"); walk(a,"del-rescan",["OK","Close"]); main(a)
@step
def ransom():
    a=S['a']; esc(a); good=S['good']=tree(DOC); shift(1); n=0
    for p in sorted(DOC.rglob("*")):
        if p.is_file() and n<150: p.write_bytes(rnd.randbytes(p.stat().st_size+64)); n+=1
    a.button("Scan now"); walk(a,"rs-scan",["OK","Close"]); snap(a,"rs-scanned",True); main(a); print(log(a)[-900:])
    bs=[t for c,t in bt(a.win)]; P(bs)
    a.menu("Tools->Back up to every plugged-in drive"); idle(a); snap(a,"rs-backup",True); ans(a,"Show the changed",wait=4,must=False); time.sleep(1.5); snap(a,"rs-changed",True)
    ans(a,"Restore all of these",wait=4,must=False); Path("C:/clean").mkdir(exist_ok=True); walk(a,"rs-rest",["Restore","OK","Yes"],dest="C:\\clean"); snap(a,"rs-end",True); print(log(a)[-900:])
    got=set(tree("C:/clean").values()); bad=tree(DOC); chg=[k for k in good if bad.get(k)!=good[k]]; P("changed files brought back as they were:",sum(good[k] in got for k in chg),"of",len(chg)); print([str(p) for p in Path("C:/clean").rglob("*")][:5])
@step
def hit():
    a=S['a']; esc(a); a.close(); D["Red"].unplug(); D["Blue"].plug()
    for p in list((Path(D["Blue"].root)/"BRODALF").rglob("*")):
        if p.is_file() and p.suffix.lower() in(".docx",".pdf",".jpg"): p.write_bytes(rnd.randbytes(p.stat().st_size+64)); p.rename(str(p)+".locked")
    a=S['a']=App(DB,wait=6); idle(a); snap(a,"hit",True); esc(a); main(a); ts=[t for c,t in bt(a.win) if t.startswith("Check every")]; a.button(ts[0]); time.sleep(1.2); snap(a,"hit-pressed-check",True); walk(a,"hit-check",["Check","OK","Close"]); snap(a,"hit-end",True); main(a)
@step
def dead():
    a=S['a']; esc(a); D["Blue"].unplug(); D["Red"].plug(); time.sleep(7); esc(a); a.keys("^3"); time.sleep(1); pick(a,"Blue",238); a.button("More"); time.sleep(.7); a.keys("m"); time.sleep(1); snap(a,"lost-ask",True); ans(a,"It is broken"); walk(a,"lost",["OK","Not now","Close","Yes"]); snap(a,"lost-end"); main(a)
    a.menu("View->Status of every drive..."); time.sleep(1); snap(a,"lost-status",True); esc(a); a.close()
for d in D.values(): d.delete()
