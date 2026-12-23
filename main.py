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
    a.button("Back up to Red"); walk(a,"b1",["OK","Close","Not now"]); a.keys("^1"); click_tree(a,"Work"); pick(a,"thesis"); 
    l=flist(a,101); l.get_item(1,0).click_input(button="right"); time.sleep(.8); snap(a,"version-menu"); a.keys("r"); Path("C:/old1").mkdir(exist_ok=True); walk(a,"old",["Restore","OK"],dest="C:\\old1"); snap(a,"old-end"); P("old version restored right:",[ (str(p),p.read_bytes()==v1) for p in Path("C:/old1").rglob("*") if p.is_file()])
    pick(a,"thesis"); a.button("Restore"); walk(a,"cur",["Restore what","Restore","OK"],dest="C:\\old1"); snap(a,"cur-end"); print(log(a)[-700:]); print([(str(p),p.stat().st_size) for p in Path("C:/old1").rglob("*")]); a.keys("^6"); time.sleep(.6); snap(a,"leftalone"); lnames(a)
@step
def deleted():
    a=S['a']; esc(a); keep=tree(DOC/"2023"); shutil.rmtree(DOC/"2023"/"Rechnungen & Belege"); (DOC/"2024"/"Bericht über Ärger 07.docx").unlink()
    a.button("Scan now"); idle(a); esc(a); a.keys("^6"); a.button("Restore deleted files"); time.sleep(1); d=modal(a)[0]; l=d.descendants(class_name="SysListView32")[0]; l.get_item(0,1).click_input(); a.keys("^a"); time.sleep(.5); snap(a,"del-sel"); ans(a,"Restore selected"); walk(a,"del-rest",["Put","Back","Restore","OK","Yes"],dest="C:\\old1"); snap(a,"del-end",True); esc(a); print(log(a)[-900:]); cmp(keep,tree(DOC/"2023"),"2023 after restoring deleted"); a.button("Scan now"); idle(a); esc(a); main(a)
@step
def star():
    a=S['a']; esc(a); (U/"Dropbox").mkdir(); a.keys("^1"); click_tree(a,"Taxes"); a.menu("Tools->Star or unstar what is selected") if False else a.win.post_message(0x111,[x for x in a.win.menu().items()[2].sub_menu().items() if "star what" in x.text().replace("&","")][0].item_id(),0); time.sleep(1.5); snap(a,"starred",True); esc(a)
    a.keys("^4"); time.sleep(.6); a.button("Add an extra place"); time.sleep(1); snap(a,"place-1",True)
    for i in range(5):
        ms=modal(a)
        if not ms: break
        if any(isfile(d) for d in ms): filedlg(a,U/"Dropbox"); snap(a,f"place-{i}b",True); continue
        d=ms[0]; es=[e for e in d.descendants(class_name="Edit") if e.is_visible()]
        if es: es[0].set_edit_text("Dropbox folder on the laptop"); snap(a,f"place-form{i}")
        for x in("Add","Set up","OK","Choose","Copy","Back up"):
            if ans(a,x,wait=1,must=False): break
        time.sleep(1); idle(a)
    snap(a,"place-end",True); main(a); lnames(a); print(tree(U/"Dropbox").keys())
@step
def wiped():
    a=S['a']; esc(a); a.close(); D["Red"].unplug(); D["Blue"].plug(); L=D["Blue"].letters[0]; ps(f"Format-Volume -DriveLetter {L} -FileSystem NTFS -NewFileSystemLabel NEU -Force -Confirm:$false"); D["Blue"].unplug()
    a=S['a']=App(DB,wait=6); idle(a); esc(a); D["Blue"].plug(); time.sleep(8); ans(a,"Yes, it was wiped"); time.sleep(1); walk(a,"wipe",["Back up now","OK","Set up drive","Not now"]); snap(a,"wipe-end",True); main(a); covered(DOC,D["Blue"].root,"blue doc after wipe"); covered(PIC,D["Blue"].root,"blue pics after wipe"); a.keys("^3"); time.sleep(.7); snap(a,"wipe-local"); lnames(a)
@step
def checkall():
    a=S['a']; esc(a); hit=[p for p in Path(D["Blue"].root,"BRODALF").rglob("IMG_000[12].JPG")][:2]
    for p in hit: st=p.stat(); b=bytearray(p.read_bytes()); b[100]^=1; p.write_bytes(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
    pick(a,"Blue",238); a.button("Check every copy"); idle(a); snap(a,"check-dam",True); walk(a,"rep",["Back up to Blue now"],n=2); snap(a,"check-rep",True); esc(a); main(a); covered(PIC,D["Blue"].root,"pics after repair"); P("damaged kept",[p.name for p in Path(D["Blue"].root).rglob("*.damaged*")])
    a.close()
for d in D.values(): d.delete()
