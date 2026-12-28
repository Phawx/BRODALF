from util import *
from lab import _letters
S={}
def assign(d,l):
    """plug d in at letter l"""
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(3)
    cur=d.letters[0]
    if cur!=l:
        vols=ps(f"Get-Partition -DiskNumber (Get-DiskImage '{d.vhd}').Number | ? DriveLetter | Set-Partition -NewDriveLetter {l}")
        print(vols)
    d.letters=[l]; d._wait(True); time.sleep(1)
def setup():
    mk(); S["red"]=Drive("RedStick",mb=1500); S["blue"]=Drive("BlueStick",mb=1500)
    cli("new",DB,C/"docs",C/"photos",quiet=True); cli("option",DB,"reserve_mb","64",quiet=True); cli("scan",DB,quiet=True)
    cli("drive",DB,S["red"].root,"Red",quiet=True); cli("drive",DB,S["blue"].root,"Blue",quiet=True)
    cli("backup",DB,S["red"].root,S["blue"].root,"--scan",quiet=True)
    S["red"].unplug()
    for i in range(5): w(C/f"docs/only blue/b{i}.txt","only on blue %d "%i+"z"*(300+i))
    cli("backup",DB,S["blue"].root,"--scan")
def story1():
    b,r=S["blue"],S["red"]
    S["rl"]=r.letters[0]
    diskpart([f'select vdisk file="{b.vhd}"',"clean","create partition primary",'format fs=ntfs quick label="STICK"',f"assign letter={r.letters[0]}"])
    b.letters=[r.letters[0]]; b._wait(True)
    a=S["a"]=App(DB,wait=8); a.shot("a1")
    press(a,"Set it up again"); see(a,"a2")
    for d in a.dialogs():
        for c in a.uia(d).descendants():
            if c.window_text()=="Red" and c.element_info.control_type=="Button": c.click_input(); print("clicked Red"); break
    time.sleep(6); see(a,"a3")
    for k in range(3):
        for t in("OK","Set it up","Back up now","Yes"):
            if a.dialogs() and press(a,t): time.sleep(5); see(a,f"a4-{k}"); break
    time.sleep(3); a.shot("a5"); main_texts(a)
def story1b():
    a=S["a"]
    if not a.dialogs(): press(a,"Back up"); time.sleep(6); see(a,"a6")
    for k in range(2):
        for t in("Back up","OK","Close"):
            if a.dialogs() and press(a,t): time.sleep(5); see(a,f"a7-{k}"); break
    r=S["red"]; l=_letters(1)[0]
    b=S["blue"]
    assign(r,l) if False else None
    diskpart([f'select vdisk file="{r.vhd}"',"attach vdisk"]); time.sleep(6)
    print(ps("Get-Volume | ft DriveLetter,FileSystemLabel,Size")); see(a,"a8-real-red"); main_texts(a)
    cli("need",DB); cli("status",DB); cli("drives",DB)
    cli("export",DB,C/"e.csv"); print((C/"e.csv").read_text(encoding="utf-8-sig"))
def story1c():
    a=S["a"]
    for d in a.dialogs(): 
        for t in("Not now","Cancel","Close","OK"):
            if press(a,t): break
    time.sleep(2); a.shot("a9"); a.menu("View->Status of every drive..."); time.sleep(2); see(a,"a10")
def close1():
    a=S["a"]; a.p.kill(); time.sleep(1)
    for k in("red","blue"):
        try:S[k].unplug()
        except Exception as e:print(e)
def setup2():
    global DB2
    D=Path("C:/pc2"); DB2=D/"two.brodalf"
    for i in range(8): w(D/f"docs/d{i}.txt",f"two {i} "+"q"*(i*40+9))
    red=S["r2"]=Drive("ONE",mb=1400); L=red.letters[0]
    cli("new",DB2,D/"docs",quiet=True); cli("option",DB2,"reserve_mb","64",quiet=True); cli("scan",DB2,quiet=True)
    cli("drive",DB2,red.root,"Blue",quiet=True); cli("backup",DB2,red.root,quiet=True); red.unplug()
    blue=S["b2"]=Drive("TWO",mb=1800)
    ps(f"Get-Partition -DriveLetter {blue.letters[0]} | Set-Partition -NewDriveLetter {L}"); blue.letters=[L]; blue._wait(True)
    cli("drive",DB2,blue.root,"Red","--new"); cli("backup",DB2,blue.root,quiet=True); blue.unplug()
    red.plug(); w(D/"docs/n1.txt","n1"); cli("backup",DB2,red.root,"--scan",quiet=True); red.unplug()
    blue.plug(); w(D/"docs/thesis.txt","the final thesis"); w(D/"docs/d1.txt","two 1 rewritten since"); cli("backup",DB2,blue.root,"--scan"); blue.unplug()
    print("== the PC is lost; the drive 'Blue' alone is plugged in, at the same letter",L)
    os.rename(D,"C:/pc2-lost"); red.plug(); S["new"]=Path("C:/new.brodalf")
    cli("recover",red.root,S["new"]); cli("restore",S["new"],"C:/back"); print(sorted(os.listdir("C:/back")))
    cli("need",S["new"]); cli("drives",S["new"])
def gui_recover():
    a=S["g"]=App(None,wait=5); print(a.menus()); a.shot("r1")
    try:a.menu("File->Recover the database from a backup drive...")
    except Exception as e:print("menu:",e)
    time.sleep(6); see(a,"r2")
    for k,t in enumerate(("Recover","OK","Save","Yes","OK")):
        if a.dialogs():
            press(a,t); time.sleep(4); see(a,f"r3-{k}")
    main_texts(a)
for f in (setup,story1,story1b,story1c,close1,setup2,gui_recover): step(f)
