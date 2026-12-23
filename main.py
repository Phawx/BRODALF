from flow import *
import lab
base=own_files(); DB=r"C:\Users\Public\F.brodalf"; os.makedirs(base+r"\Dropbox",exist_ok=True)
for a in (("new",DB,base+r"\Documents"),("scan",DB),("star",DB,"Documents","Taxes 2025"),("place",DB,base+r"\Dropbox","Dropbox folder on the laptop"),("add",DB,base,"--take-in")): cli(*a)
start([DB],5)
def g():
    d=dlg(1)
    if d: look("open"); keys("{ESC}",1)
    btn("Add backup root"); picker(base); look("parent-of-place"); answer("p",[("Take it in","Take"),("zzz","")],3,3)
step("parent",g); step("quit",quit_app)
# reverse: a photo disk is a root, away; a new drive gets its letter
cam=Drive("PHOTOS",fs="exfat",mb=600); os.makedirs(cam.root+"DCIM"); open(cam.root+r"DCIM\p1.jpg","wb").write(b"p"*9000); cli("add",DB,cam.root+"DCIM"); cli("scan",DB)
cam.unplug(); lab._given.discard(cam.letters[0]); new=Drive("NEWDISK",mb=1500); print(cam.root,new.root); cli("drive",DB,new.root,"New disk")
start([DB],5)
def h():
    look("open2"); answer("o",[("Use this drive","Set it up as a backup drive"),("Name this drive","Set up drive"),("Test it first","Back up now"),("zzz","")],5,3); front(APP["h"]); btn("Set up a drive"); time.sleep(1); print(menu_items()); pop_menu("NEWDISK","menu"); answer("s",[("Name this drive","Set up drive"),("Test it first","Back up now"),("zzz","")],5,3); look("end-state"); main_text()
step("reverse",h); step("quit",quit_app)
