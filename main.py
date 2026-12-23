from hp import *
files(13); D={}   # 14*60 = 840 MB video + 61 MB photos
def a_start(): A[0]=App(None); newdb([DOCS,PICS],DOCS/"My backups.brodalf")
def b_small():
    D["s"]=Drive("Small",mb=1100,fs="exfat"); time.sleep(4); flow(SETUP,120,"small"); see("small-done"); truth(D["s"]); tab(3); see("small-local"); tab(2); see("small-next")
def c_big():
    D["s"].unplug(); time.sleep(3); tab(1); see("small-gone")
    D["g"]=Drive("Large",mb=3000); time.sleep(4); flow(SETUP,120,"large"); see("large-done"); truth(D["g"])
def d_small_again():
    D["s"].plug(); time.sleep(5); see("both"); tab(3); see("both-local")
def e_third():
    D["t"]=Drive("Third",mb=1100); time.sleep(4); flow(SETUP,120,"third"); see("third-done"); truth(D["s"],D["g"],D["t"])
    s=srcs(); 
def f_changes():
    for i in range(0,10): (DOCS/f"Taxes/tax {i:02}.pdf").write_bytes(b"changed %d"%i*4000)
    shutil.move(str(PICS/"Holiday"),str(DOCS/"Holiday moved")); (PICS/"Video/clip 1.mp4").unlink()
    see("changed-unscanned"); press("Scan now"); flow(["OK","Close"],60,"scan"); see("changed-scanned")
    press("Back up"); see("menu",False); A[0].keys("{ESC}"); A[0].menu("Tools->Back up to every plugged-in drive"); flow(["Back up","OK"],100,"every"); see("every-done"); truth(D["s"],D["g"],D["t"])
def g_lost():
    D["g"].unplug(); time.sleep(4); see("large-unplugged"); tab(3); see("local"); 
def h_newpc():
    A[0].close(); shutil.copytree(DOCS,r"C:\keep\Documents"); shutil.copytree(PICS,r"C:\keep\Pictures")
    A.append({}); 
    shutil.rmtree(DOCS,ignore_errors=True); shutil.rmtree(PICS,ignore_errors=True); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
    DOCS.mkdir(exist_ok=True); PICS.mkdir(exist_ok=True)
    A[0]=App(None); see("newpc"); press("Recover the database from a backup drive",False) or A[0].menu("File->Recover the database from a backup drive..."); time.sleep(4); see("recover",False)
    flow(["Recover the database from","Open the","Open it","Use","Recover","Save","Yes","Continue","OK","Not now"],60,"recover"); see("recovered")
def i_restore():
    tab(6); see("restore-tab"); press("Restore everything"); time.sleep(2); see("r-all",False)
    flow(["Restore all","Continue","Choose","Restore","OK"],4,"r-pre") if not any("Choose this folder" in c.window_text() for w in A[0].dialogs() for c in w.descendants()) else None
    folder(r"C:\back"); flow(["Restore","Start","Yes","OK"],120,"r-all"); see("restored-small-third")
    s={}
    for p in Path(r"C:\keep").rglob("*"):
        if p.is_file() and not p.name.startswith("My backups") and p.name!="desktop.ini": s[str(p)]=h(p)
    A[1]["s"]=s; cmp(r"C:\back",s)
    D["g"].plug(); time.sleep(5); see("large-back"); press("Continue the restore") or (tab(6), press("Continue")); flow(["Restore","OK"],90,"cont"); see("continued"); cmp(r"C:\back",s)
def m_check():
    tab(3); A[0].win.set_focus(); press("Check every copy"); flow(["Check every copy","OK"],120,"check"); see("checked")
def j_inplace():
    tab(1); see("files-now"); tab(6); see("restore-now"); press("Restore everything"); see("inplace",False); flow(["To where they were","Put them back","Restore to","Restore them where","Restore","Choose this folder","OK"],60,"inplace"); see("after-inplace"); tab(3); see("local-now"); press("Restore it"); see("restore-it",False); flow(["Restore","Choose this folder","OK"],90,"restore-it"); see("after-restore-it"); 
    print("Documents now:",sum(1 for p in DOCS.rglob("*") if p.is_file()),"Pictures:",sum(1 for p in PICS.rglob("*") if p.is_file()))
for f in (a_start,b_small,c_big,d_small_again,e_third,f_changes,g_lost,h_newpc,i_restore,j_inplace,m_check): step(f)
