from util import *
S={}
def setup():
    mk(); S["red"]=Drive("RedStick",mb=1500); S["blue"]=Drive("BlueStick",mb=1500)
    cli("new",DB,C/"docs",C/"photos",quiet=True); cli("option",DB,"reserve_mb","64",quiet=True); cli("scan",DB,quiet=True)
    cli("drive",DB,S["red"].root,"Red",quiet=True); cli("drive",DB,S["blue"].root,"Blue",quiet=True)
    cli("backup",DB,S["red"].root,S["blue"].root,"--scan",quiet=True)
    S["red"].unplug()
    for i in range(5): w(C/f"docs/only blue/b{i}.txt","only on blue %d "%i+"z"*(300+i))
    cli("backup",DB,S["blue"].root,"--scan"); os.remove(C/"docs/only blue/b4.txt"); cli("scan",DB)
def wiped():
    b,r=S["blue"],S["red"]
    diskpart([f'select vdisk file="{b.vhd}"',"clean","create partition primary",'format fs=ntfs quick label="STICK"',f"assign letter={r.letters[0]}"])
    b.letters=[r.letters[0]]; b._wait(True)
    a=S["a"]=App(DB,wait=8); a.shot("a1")
    press(a,"Set it up again"); see(a,"a2")
    for d in a.dialogs():
        for c in a.uia(d).descendants():
            if c.window_text()=="Red" and c.element_info.control_type=="Button": c.click_input(); print("clicked Red"); break
    time.sleep(6); see(a,"a3"); press(a,"Set it up"); time.sleep(8); see(a,"a4"); main_texts(a)
def real_red():
    a=S["a"]; r=S["red"]
    diskpart([f'select vdisk file="{r.vhd}"',"attach vdisk"]); time.sleep(8)
    print(ps("Get-Volume | ft DriveLetter,FileSystemLabel,Size")); see(a,"a5-real-red"); main_texts(a)
    a.menu("Tools->Settings...") if False else None
    print(a.menus())
def after():
    a=S["a"]; a.p.kill(); time.sleep(1.5)
    cli("need",DB); cli("status",DB); cli("deleted",DB); cli("search",DB,"b4.txt"); cli("export",DB,C/"e.csv"); print((C/"e.csv").read_text(encoding="utf-8-sig"))
    print(ps("Get-ChildItem -Recurse -File Z:\\BRODALF,E:\\BRODALF -ErrorAction SilentlyContinue | % FullName"))
for f in (setup,wiped,real_red,after): step(f)
