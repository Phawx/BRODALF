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
S['a']=App(DB,wait=6); idle(S['a']); esc(S['a'])
@step
def wiped():
    a=S['a']; esc(a); a.close(); D["Red"].unplug(); D["Blue"].plug(); L=D["Blue"].letters[0]; ps(f"Format-Volume -DriveLetter {L} -FileSystem NTFS -NewFileSystemLabel NEU -Force -Confirm:$false"); D["Blue"].unplug()
    a=S['a']=App(DB,wait=6); idle(a); esc(a); D["Blue"].plug(); time.sleep(8); ans(a,"Yes, it was wiped"); time.sleep(1); walk(a,"wipe",["Set it up again","Back up now","OK","Set up drive","Not now"]); snap(a,"wipe-end",True); main(a); covered(DOC,D["Blue"].root,"blue doc after wipe"); covered(PIC,D["Blue"].root,"blue pics after wipe"); a.keys("^3"); time.sleep(.7); snap(a,"wipe-local"); lnames(a)
@step
def checkall():
    a=S['a']; esc(a); hit=[p for p in Path(D["Blue"].root,"BRODALF").rglob("IMG_000[12].JPG")][:2]
    for p in hit: st=p.stat(); b=bytearray(p.read_bytes()); b[100]^=1; p.write_bytes(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
    pick(a,"Blue",238); a.button("Check every copy"); idle(a); snap(a,"check-dam",True); walk(a,"rep",["Back up to Blue now"],n=2); snap(a,"check-rep",True); esc(a); main(a); covered(PIC,D["Blue"].root,"pics after repair"); P("damaged kept",[p.name for p in Path(D["Blue"].root).rglob("*.damaged*")])
    a.close()
for d in D.values(): d.delete()
