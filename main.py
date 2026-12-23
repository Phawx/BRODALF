from flow import *
import lab
base=own_files(); H=tree_hash(base)
red=Drive("Red WD", mb=2500)
def a(): start(); wiz([base+r"\Documents",base+r"\Pictures"], r"C:\Users\Public\My backups","wiz"); look("scanned")
step("wizard",a)
SET=[("Name this drive","Set up drive"),("Test it first","Back up now"),("Set it up as a backup drive","Set it up as a backup drive")]
def b():
    btn("Set up a drive"); time.sleep(1); shot("setup-press"); print(menu_items()); pop_menu("Red WD","setup-menu") ; answer("setup",SET); idle(120); time.sleep(1); look("backup1"); main_text(); table(0)
step("first drive",b)
def c():
    global stick
    stick=Drive("KINGSTON", fs="exfat", mb=1600); time.sleep(4); look("second-plugged"); answer("second",SET); idle(120); time.sleep(1); look("backup2"); main_text(); answer("second-after",[("zzz","zzz")],3)
step("second drive",c)
def tabs(tag):
    for i in range(1,7): front(APP["h"]); keys("^%d"%i,1.2); shot(f"{tag}-tab{i}")
step("tabs",tabs,"full")
for r in (red.root,stick.root):
    for p in Path(r).glob("BRODALF/READ ME.txt"): print(p, "\n", p.read_text("utf-8-sig","replace"))
    got=set(tree_hash(r).values()); print(r,"every file there by hash:", all(v in got for v in H.values()))
def d_():
    front(APP["h"]); btn("Check drive"); time.sleep(.5); pop_menu("Red WD","check-menu"); answer("check",[("Check every copy","Check every copy")],3); idle(120); time.sleep(1); look("checked"); main_text()
step("check",d_)
def one():
    front(APP["h"]); keys("^1",.5); os.remove(base+r"\Documents\budget 9.docx"); open(base+r"\Documents\budget 19.docx","ab").write(b"more"); 
    btn("Scan now"); time.sleep(3); idle(); look("rescan"); answer("rescan",[("zzz","")],2,2); main_text()
    keys("^6",1); shot("restore-tab"); main_text(); btn("Restore deleted files"); time.sleep(1); look("rest-del")
    picker(r"C:\Users\Public\Restored"); answer("rest-del",[("Restore","Restore")],4,3); idle(); look("rest-del-done"); main_text()
    keys("^1",1); 
step("lose a file",one)
def every():
    front(APP["h"]); keys("^6",1); btn("Restore everything"); time.sleep(1); look("rest-all"); os.makedirs(r"C:\Users\Public\All",exist_ok=True); picker(r"C:\Users\Public\All"); answer("rest-all",[("Restore","Restore")],4,3); idle(120); time.sleep(1); look("rest-all-done"); main_text()
    got=tree_hash(r"C:\Users\Public\All"); print(len(got), "restored;", sum(1 for k,v in got.items() if H.get(k)==v), "same as at first;", [k for k in got if H.get(k)!=got[k]])
step("restore all",every)
def reuse():
    red.unplug(); time.sleep(3); look("red-away"); L=red.letters[0]; lab._given.discard(L); cam=Drive("CAMERA",fs="exfat",mb=600); print("camera at",cam.root,"red was",red.root)
    os.makedirs(cam.root+"DCIM"); open(cam.root+r"DCIM\p1.jpg","wb").write(b"p"*9000); time.sleep(3); look("camera-plugged"); answer("camera",[("Never ask","Not now")],3,4)
    front(APP["h"]); keys("^1",.8); btn("Add backup root"); picker(cam.root+"DCIM"); look("camera-root"); answer("camera-root",[("zzz","")],3,3); main_text()
step("letter reused",reuse)
step("quit",quit_app); shot("end"); print(ps(r"Get-Content $env:LOCALAPPDATA\BRODALF\brodalf.log -Tail 80"))
