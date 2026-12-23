from c1lib import *
import dpi
files()
for i in range(2500): mk(DOC/"Many"/f"note number {i:05d} about something.txt",300)
DB=U/"Documents"/"family.brodalf"; env={}
cli("new",DB,DOC,PIC); cli("scan",DB)
red=Drive("Red WD",mb=1500); cli("drive",DB,red.root,"Red WD","--location","Box 3, garage shelf"); cli("backup",DB,red.root,"--accept-changes")
blue=Drive("Blue",mb=1300,fs="exfat"); cli("drive",DB,blue.root,"Blue exFAT"); cli("backup",DB,blue.root)
small=Drive("Small",mb=620); cli("drive",DB,small.root,"Small stick"); cli("backup",DB,small.root)
cli("star",DB,"Work","thesis.docx"); (U/"Dropbox").mkdir(); cli("place",DB,U/"Dropbox","Dropbox"); cli("backup",DB,U/"Dropbox")
shift(9)
for i in range(3): (DOC/"thesis.docx").write_bytes(bytes([65+i])*50000); mk(DOC/f"n{i}.txt"); cli("scan",DB,quiet=True); cli("backup",DB,red.root,quiet=True)
# damage two copies on red silently
hit=[p for p in Path(red.root,"BRODALF").rglob("invoice 2023-00[01].pdf")]
for p in hit: b=bytearray(p.read_bytes()); b[5]^=255; st=p.stat(); p.write_bytes(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
P("damaged",hit)
os.remove(DOC/"2025"/"Bericht über Ärger 05.docx"); mk(DOC/"2025"/"Bericht über Ärger 06.docx")
cli("check",DB,red.root,quiet=True); cli("scan",DB,quiet=True); small.unplug()
S={}
def tour(tag,dlg=False):
    a=App(DB,wait=6); S['a']=a; idle(a); snap(a,tag+"-open",True)
    for i in range(4):
        if modal(a): 
            a.keys("{ESC}"); time.sleep(.5)
    for i in range(1,7):
        a.win.set_focus(); a.keys(f"^{i}"); time.sleep(.9); snap(a,f"{tag}-tab{i}")
    if dlg:
        for mi,names in dlg.items():
            m=a.win.menu().items()[mi].sub_menu().items()
            for k in names:
                try:
                    m=a.win.menu().items()[mi].sub_menu().items(); it=m[k] if isinstance(k,int) else [x for x in m if k in x.text().replace("&","")][0]
                    P("menu",it.text()); a.win.post_message(0x111,it.item_id(),0); time.sleep(1.6); snap(a,f"{tag}-m{mi}-{str(k)[:12].replace(' ','_')}",tag.startswith("en"))
                    for _ in range(3):
                        if modal(a): a.keys("{ESC}"); time.sleep(.5)
                    if modal(a): P("ESC did not close"); dump(a)
                except Exception as e: print(k,e)
    return a
def pref(lang=None,theme=None):
    import winreg
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,KEY)
    if lang: winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,lang)
    if theme is not None: winreg.SetValueEx(k,"Appearance",0,winreg.REG_DWORD,theme)
KEY="Software\\BRODALF"
V={1:["Status of every","Files at ris","Largest","Older versions","Deleted","Damaged","in use","left alone"],2:["Settings","Set up an","Add an extra","Check a drive","Change where","Encrypt what","Check files for"],3:["What the file","How long","About"]}
@step
def en():
    a=tour("en100",V); print(a.menus())
    a.win.set_focus(); a.keys("^1"); 
    tr=a.win.descendants(class_name="SysTreeView32")[0]; tr.set_focus(); a.keys("{HOME}{RIGHT}{DOWN}{DOWN}{DOWN}{DOWN}"); time.sleep(1); snap(a,"tree-many"); lnames(a)
    a.keys("^f"); a.keys("invoice 2023"); time.sleep(1.5); snap(a,"search"); lnames(a); a.keys("{TAB}{DOWN}{DOWN}"); time.sleep(1); snap(a,"search-pick"); lnames(a)
    a.win.move_window(0,0,900,600); time.sleep(1.5); snap(a,"narrow"); a.win.move_window(0,0,640,480); time.sleep(1.5); snap(a,"tiny"); a.close()
@step
def de100dark():
    pref("de",2); a=tour("de100d",{1:[8,9,10,11,12,13,14,15,16],2:[21,16,17,8],3:[3,4,5]}); print(a.menus()); a.close()
@step
def de150():
    P(dpi.set_scale(150)); time.sleep(3); pref("de",1); a=tour("de150",{1:[8,9,10,12],2:[21,16,17],3:[3]}); a.close()
@step
def en125():
    P(dpi.set_scale(125)); time.sleep(3); pref("en",2); a=tour("en125d"); P(dpi.set_scale(100)); time.sleep(3); snap(a,"live-125to100"); P(dpi.set_scale(150)); time.sleep(3); snap(a,"live-100to150"); a.close()
for d in(red,blue,small): d.delete()
