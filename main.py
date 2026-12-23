from c1lib import *
import dpi
from pywinauto import mouse
files()
DB=U/"Documents"/"family.brodalf"
cli("new",DB,DOC,PIC,quiet=True); cli("scan",DB,quiet=True)
red=Drive("Red WD",mb=1500); cli("drive",DB,red.root,"Red WD","--location","Box 3, garage shelf"); cli("backup",DB,red.root,quiet=True)
S={}
def esc(a,n=4):
    for _ in range(n):
        if modal(a): a.keys("{ESC}"); time.sleep(.6)
def click_tree(a,name):
    from pywinauto import Application
    t=a.win.descendants(class_name="SysTreeView32")[0]
    r=t.rectangle()
    def go(n):
        if n.text().startswith(name): return n
        for c in n.children():
            x=go(c)
            if x: return x
    for root in t.roots():
        n=go(root)
        if n: n.ensure_visible(); c=n.client_rect(); mouse.click(coords=(r.left+c.left+15,r.top+(c.top+c.bottom)//2+2)); return
KEY="Software\\BRODALF"
def pref(lang=None,theme=None):
    import winreg
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,KEY)
    if lang: winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,lang)
    if theme is not None: winreg.SetValueEx(k,"Appearance",0,winreg.REG_DWORD,theme)
@step
def search():
    a=S['a']=App(DB,wait=6); idle(a); esc(a); a.keys("^1^f"); a.keys("invoice 2023"); time.sleep(1.5); snap(a,"search")
    click_tree(a,"Summer"); time.sleep(1.2); snap(a,"search-then-click-folder"); lnames(a)
    a.keys("^f"); a.keys("{ESC}"); time.sleep(.5); snap(a,"search-esc")
@step
def enc():
    a=S['a']; a.keys("^5"); time.sleep(.6); a.button("Set a passphrase"); time.sleep(1); snap(a,"pass-dlg",True)
    a.keys("short"); snap(a,"pass-short"); a.keys("{TAB}"); a.keys("x"); 
    d=modal(a)[0]; es=[e for e in d.descendants(class_name="Edit") if e.is_visible()]
    for e in es: e.set_edit_text("correct horse 9")
    time.sleep(.5); snap(a,"pass-ok"); ans(a,"OK",must=False,wait=3) or ans(a,"Set"); time.sleep(2); snap(a,"pass-after",True); 
    for b in("Save","Later","OK","Close"):
        if modal(a) and ans(a,b,wait=1,must=False): break
    time.sleep(1); snap(a,"pass-after2",True)
    if modal(a) and any(isfile(d) for d in modal(a)): filedlg(a,U/"Documents"/"sheet.html"); snap(a,"sheet-after",True)
    ans(a,"Keep the file",wait=6,must=False); time.sleep(1); esc(a); ps("Get-Process msedge,chrome,firefox -ErrorAction SilentlyContinue | Stop-Process -Force")
    a.win.set_focus()
@step
def encdrive():
    a=S['a']; S['g']=g=Drive("Vault",mb=1400); time.sleep(6); snap(a,"vault-in"); ans(a,"Set it up"); snap(a,"vault-name",True)
    ans(a,"Encrypt the files",wait=2,must=False); time.sleep(.5); ans(a,"Also hide",wait=2,must=False); snap(a,"vault-enc"); ans(a,"OK"); snap(a,"vault-next",True); ans(a,"Back up now",wait=5,must=False); idle(a); snap(a,"vault-done",True); print(log(a)[-2500:]); esc(a)
    print("on vault:",[str(p.relative_to(g.root)) for p in list(Path(g.root).rglob("*"))[:14]])
    main(a)
@step
def encfolder():
    a=S['a']; a.keys("^1"); click_tree(a,"Taxes"); time.sleep(1); snap(a,"taxes"); a.button("Encrypt it"); time.sleep(1.2); snap(a,"taxes-ask",True); ans(a,"Encrypt",wait=2,must=False) or ans(a,"OK",must=False); time.sleep(1); snap(a,"taxes-after",True); esc(a); a.keys("^5"); time.sleep(1); snap(a,"enc-tab"); main(a)
    mk(DOC/"Taxes"/"2025"/"new tax.pdf"); a.button("Scan now"); idle(a); esc(a); a.keys("^2"); time.sleep(1); snap(a,"enc-next"); lnames(a)
    a.menu("Tools->Back up to every plugged-in drive"); idle(a); snap(a,"enc-backed",True); print(log(a)[-1800:]); esc(a); print([str(p) for p in Path(red.root).rglob("*") if "tax" in p.name.lower()])
@step
def reopen():
    a=S['a']; a.close(); a=S['a']=App(DB,wait=6); snap(a,'reopened',True); idle(a); esc(a); R=Path("C:/r1"); R.mkdir()
    red.unplug(); time.sleep(5); esc(a); snap(a,"only-vault"); a.keys("^6"); time.sleep(1); a.button("Restore everything"); time.sleep(1.5); snap(a,"vr-0",True)
    for i in range(7):
        idle(a); ms=modal(a)
        if not ms: break
        snap(a,f"vr-{i+1}",True)
        if any(isfile(d) for d in ms): filedlg(a,R); continue
        ed=[e for d in ms for e in d.descendants(class_name="Edit") if e.is_visible()]
        if ed and i<6 and not S.get('w'): S['w']=1; ed[0].set_edit_text("wrong one here"); ans(a,"OK",wait=2,must=False); time.sleep(2); snap(a,"wrong-pass",True); ed[0].set_edit_text("correct horse 9"); ans(a,"OK",wait=2,must=False); continue
        for x in("Restore","Choose","Continue","OK","Yes"):
            if ans(a,x,wait=1,must=False): break
        else: break
    snap(a,"vr-end",True); print(log(a)[-2000:]); print(os.listdir(R)); got=tree(R); print(len(got)); 
    if (R/"Work").exists(): cmp(tree(DOC),tree(R/"Work"),"docs restored from vault"); cmp(tree(PIC),tree(R/"Family"),"pics restored from vault")
    esc(a); a.keys("^1"); time.sleep(.5)
@step
def leftalone():
    a=S['a']; esc(a); R=Path("C:/r1"); f=R/"Work"/"thesis.docx"
    if f.exists(): f.write_bytes(b"mine now")
    a.keys("^6"); time.sleep(.6); a.button("Restore everything"); time.sleep(1.2)
    for i in range(6):
        idle(a); ms=modal(a)
        if not ms: break
        if any(isfile(d) for d in ms): filedlg(a,R); continue
        for x in("Restore","Choose","Continue","OK","Yes"):
            if ans(a,x,wait=1,must=False): break
        else: break
    time.sleep(1); snap(a,"leftalone",True); esc(a); snap(a,"leftalone2"); lnames(a); print(f.read_bytes()[:20]); a.close()
def tour(tag,ks):
    ps('Get-Process brodalf -ErrorAction SilentlyContinue | Stop-Process -Force'); time.sleep(1)
    a=App(DB,wait=6); idle(a); snap(a,tag+"-open"); esc(a)
    for i in range(1,7): a.win.set_focus(); a.keys(f"^{i}"); time.sleep(.9); snap(a,f"{tag}-tab{i}")
    for mi,k in ks:
        try:
            m=a.win.menu().items()[mi].sub_menu().items(); it=m[k]; P("menu",it.text()); a.win.post_message(0x111,it.item_id(),0); time.sleep(1.6); snap(a,f"{tag}-m{mi}-{k}"); esc(a)
        except Exception as e: print(k,e)
    return a
red.plug()
@step
def de150():
    P(dpi.set_scale(150)); time.sleep(3); pref("de",1); a=tour("de150",[(1,10),(1,11),(2,13),(2,21),(3,3)]); a.close()
@step
def en125():
    P(dpi.set_scale(125)); time.sleep(3); pref("en",2); a=tour("en125d",[(1,11),(2,21),(2,13)]); P(dpi.set_scale(100)); time.sleep(3); snap(a,"live-125to100"); P(dpi.set_scale(150)); time.sleep(3); snap(a,"live-100to150"); a.close()
red.delete(); S['g'].delete()
