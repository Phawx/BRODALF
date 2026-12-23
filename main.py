from lab import *
import os, shutil, time, traceback
os.environ["BRODALF_PASSPHRASE"]="longenough1"; os.environ["BRODALF_NEW_PASSPHRASE"]="longenough1"
def step(f):
    print("\n######", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc()
P=Path("C:/Users/Public/Documents/Letters"); DB=Path("C:/Users/Public/family.brodalf"); D={}
def wr(n,t): (P/n).parent.mkdir(parents=True,exist_ok=True); (P/n).write_text(t,encoding="utf-8")
def setup():
    for n in ("letter to Anna.txt","budget.txt","plan.txt","recipes.txt","trips/italy.txt"): wr(n,"first version of "+n)
    cli("new",DB,P); cli("scan",DB)
    D["Red"]=Drive("Red",fs="ntfs",mb=1200); D["Blue"]=Drive("Blue",fs="exfat",mb=1200)
    cli("drive",DB,D["Red"].root,"Red"); cli("drive",DB,D["Blue"].root,"Blue"); cli("backup",DB,"--plugged"); cli("need",DB)
def edited_drives_away():
    D["Red"].unplug(); D["Blue"].unplug()
    wr("letter to Anna.txt","a whole week of new work on the letter, on no drive at all"); cli("scan",DB)
    for c in (("tree",),("search","letter"),("versions","Letters/letter to Anna.txt"),("need",),("changed",)): cli(c[0],DB,*c[1:])
    cli("search",DB,"letter","--json")
def gui_edited():
    app=App(DB,wait=8); app.shot("g1-open")
    try:
        try:
            lv=[c for c in app.win.descendants() if c.class_name() in("SysListView32",) and c.is_visible()]
            for c in lv: print("list",c.control_id(),c.texts()[:60])
            for c in lv:
                try:
                    t=[c.get_item(i).text() for i in range(c.item_count())]; print(t)
                    for i,x in enumerate(t):
                        if x.startswith("letter"): c.get_item(i).click(); time.sleep(1.5); app.shot("g2-letter"); print(app.texts()); raise StopIteration
                except StopIteration: raise
                except Exception as x: print("x",x)
        except StopIteration: pass
        for c in app.win.descendants(class_name="SysTreeView32"):
            if c.is_visible(): print("tree",c.texts()[:40])
        print(app.menus()[:300])
        for c in app.win.descendants(class_name="Edit"):
            if c.is_visible() and c.is_enabled(): print("edit",c.control_id(),c.window_text()); 
        eds=[c for c in app.win.descendants(class_name="Edit") if c.is_visible() and c.is_enabled()]
        if eds: eds[0].click_input(); app.keys("letter"); time.sleep(2); app.shot("g3-search")
        app.shot("g4")
    finally: app.close()
def copied_over():
    D["Red"].plug(); D["Blue"].plug(); time.sleep(2)
    shutil.copyfile(P/"budget.txt",P/"plan.txt"); cli("scan",DB)
    for c in (("tree",),("search","plan"),("versions","Letters/plan.txt"),("restore-plan",),("restore",Path("C:/out1"))): cli(c[0],DB,*c[1:])
def broken_first():
    cli("backup",DB,"--plugged"); cli("drive-lost",DB,"Red","broken","--yes"); cli("restore-plan",DB); cli("tree",DB)
    cli("restore",DB,"C:/out2"); cli("drive-found",DB,"Red")
def locked_new():
    import msvcrt, ctypes
    wr("mail.pst","outlook"); k=ctypes.WinDLL("kernel32"); k.CreateFileW.restype=ctypes.c_void_p
    x=k.CreateFileW(str(P/"mail.pst"),0x80000000,0,None,3,0,None); cli("scan",DB); cli("backup",DB,"--plugged"); cli("restore-plan",DB); cli("versions",DB,"Letters/mail.pst"); cli("restore",DB,"C:/out3"); cli("need",DB)
    k.CloseHandle(ctypes.c_void_p(x)); cli("scan",DB); cli("backup",DB,"--plugged"); cli("need",DB)
def case_and_clone():
    os.rename(P/"budget.txt",P/"Budget.TXT"); os.rename(P/"trips",P/"TRIPS"); cli("scan",DB)
    for c in ("tree","need","deleted","changed","sets"): cli(c,DB)
    cli("versions",DB,"Letters/Budget.TXT"); cli("backup",DB,"--plugged"); cli("target",DB,"3")
    G=Drive("Green",fs="ntfs",mb=1200); shutil.copytree(D["Red"].root+"BRODALF",G.root+"BRODALF"); cli("need",DB); cli("sets",DB); cli("status",DB); cli("drives",DB); cli("tree",DB)
    cli("restore-plan",DB); D["Red"].unplug(); cli("need",DB); cli("check",DB,"Red"); cli("need",DB); cli("status",DB); G.delete()
for f in (setup,edited_drives_away,gui_edited,copied_over,broken_first,locked_new,case_and_clone): step(f)
