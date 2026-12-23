from hp import *
files(13); D={}   # 14*60 = 840 MB video + 61 MB photos
def a_start(): A[0]=App(None); newdb([DOCS,PICS],DOCS/"My backups.brodalf")
def b_small():
    D["s"]=Drive("Small",mb=1100,fs="exfat"); time.sleep(4); flow(SETUP,120,"small"); see("small-done"); truth(D["s"]); tab(3); tab(2); see("small-next")
def c_big():
    D["s"].unplug(); time.sleep(3); tab(1); see("small-gone")
    D["g"]=Drive("Large",mb=3000); time.sleep(4); flow(SETUP,120,"large"); see("large-done"); truth(D["g"])
def d_small_again():
    D["s"].plug(); time.sleep(5); see("both"); tab(3); None
def e_third():
    D["t"]=Drive("Third",mb=1100); time.sleep(4); flow(SETUP,120,"third"); see("third-done"); truth(D["s"],D["g"],D["t"])
    s=srcs(); 
def f_changes():
    for i in range(0,10): (DOCS/f"Taxes/tax {i:02}.pdf").write_bytes(b"changed %d"%i*4000)
    shutil.move(str(PICS/"Holiday"),str(DOCS/"Holiday moved")); (PICS/"Video/clip 1.mp4").unlink()
    press("Scan now"); flow(["OK","Close"],60,"scan"); see("changed-scanned")
    press("Back up"); see("menu",False); A[0].keys("{ESC}"); A[0].menu("Tools->Back up to every plugged-in drive"); flow(["Back up","OK"],100,"every"); see("every-done"); truth(D["s"],D["g"],D["t"])
def g_lost():
    D["g"].unplug(); time.sleep(4); see("large-unplugged"); tab(3); see("local"); 
def h_newpc():
    A[0].close(); shutil.copytree(DOCS,r"C:\keep\Documents"); shutil.copytree(PICS,r"C:\keep\Pictures")
    A.append({}); 
    shutil.rmtree(DOCS,ignore_errors=True); shutil.rmtree(PICS,ignore_errors=True); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
    DOCS.mkdir(exist_ok=True); PICS.mkdir(exist_ok=True)
    A[0]=App(None); see("newpc"); press("Recover the database from a backup drive",False) or A[0].menu("File->Recover the database from a backup drive..."); time.sleep(4); see("recover",False)
    flow(["Recover the database from","Open the","Open it","Use","Recover","Save","Yes","Continue","OK","Restore it from my backup drives","Restore it too","Back where it was"],60,"recover"); see("recovered")
def i_restore():
    s={}
    for p in Path(r"C:\keep").rglob("*"):
        if p.is_file() and not p.name.startswith("My backups") and p.name!="desktop.ini": s[str(p)]=h(p)
    A[1]["s"]=s
    flow(["Restore it from my backup drives","Restore it too","Back where it was","Restore","OK","Not now"],60,"in-place"); see("in-place-done")
    for k in range(2):
        if has("Restore it..."): press("Restore it..."); flow(["Restore it from my backup drives","Restore it too","Back where it was","Restore","OK"],60,"again")
    see("restored"); tab(6); see("restored-tab"); cmp(DOCS,s); cmp(PICS,s); 
def j_after():
    tab(1); press("Scan now"); flow(["OK","Not now"],40,"scan"); see("rescan"); tab(3); see("local"); truth(D["s"],D["t"])
for f in (a_start,b_small,c_big,d_small_again,e_third,f_changes,g_lost,h_newpc,i_restore,j_after): step(f)
