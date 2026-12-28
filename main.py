from util import *
S={}
def setup():
    mk(); S["red"]=Drive("RedStick",mb=1500); S["blue"]=Drive("BlueStick",mb=1500)
    cli("new",DB,C/"docs",C/"photos"); cli("option",DB,"reserve_mb","64"); cli("scan",DB)
    cli("drive",DB,S["red"].root,"Red"); cli("drive",DB,S["blue"].root,"Blue")
    cli("backup",DB,S["red"].root,S["blue"].root,"--scan")
    S["red"].unplug()
    for i in range(5): w(C/f"docs/only blue/b{i}.txt","only on blue %d "%i+"z"*(300+i))
    cli("backup",DB,S["blue"].root,"--scan"); cli("drives",DB); cli("need",DB)
def reformat_blue():
    b,r=S["blue"],S["red"]
    diskpart([f'select vdisk file="{b.vhd}"',"clean","create partition primary",'format fs=ntfs quick label="STICK"',f"assign letter={r.letters[0]}"])
    b.letters=[r.letters[0]]; b._wait(True)
    cli("need",DB); cli("drives",DB)
def gui():
    a=S["a"]=App(DB,wait=8); see(a,"01-open"); main_texts(a)
def gui2():
    a=S["a"]
    for i in range(6):
        ok=press(a,"Set it up again") or press(a,"Set it up as")
        time.sleep(3); see(a,f"02-setup{i}")
        if not a.dialogs(): break
        if i>0:
            for t in("That drive","OK","Yes","Set it up","Next"):
                if press(a,t): break
            time.sleep(3); see(a,f"03-after{i}")
    main_texts(a)
def gui3():
    a=S["a"]; r=S["red"]
    a.shot("04"); 
    # give the real Red another letter
    r2=_letters(1)[0]
    diskpart([f'select vdisk file="{r.vhd}"',"attach vdisk"]); time.sleep(4)
    print(ps("Get-Volume | ft DriveLetter,FileSystemLabel,Size")); see(a,"05-red-plugged"); main_texts(a)
def rest():
    S["a"].close(); cli("drives",DB); cli("need",DB); cli("status",DB)
from lab import _letters
for f in (setup,reformat_blue,gui,gui2,gui3,rest): step(f)
