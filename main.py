from util import *
S={}
def at(d,l):
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(4)
    ps(f"$n=(Get-DiskImage '{d.vhd}').Number; $p=Get-Partition -DiskNumber $n | ? Type -ne Reserved | select -Last 1; if($p.DriveLetter -ne '{l}'){{ Set-Partition -InputObject $p -NewDriveLetter {l} }}")
    d.letters=[l]; d._wait(True); time.sleep(1)
def setup():
    mk(8); r=S["red"]=Drive("OLD",mb=1300); S["L"]=r.letters[0]
    cli("new",DB,C/"docs",C/"photos",quiet=True); cli("option",DB,"reserve_mb","64",quiet=True); cli("scan",DB,quiet=True)
    cli("drive",DB,r.root,"Red",quiet=True); cli("backup",DB,r.root)
    print("== everything on Red is copied to a bigger, new drive"); s=S["spare"]=Drive("NEWBIG",mb=2600)
    subprocess.run(["robocopy",r.root,s.root,"/E","/COPY:DAT","/DCOPY:DAT","/XD","System Volume Information","$RECYCLE.BIN"],capture_output=True,text=True); s.unplug()
    w(C/"docs/letter.txt","the letter"); w(C/"docs/work/d1.txt","doc 1, second version"); cli("backup",DB,r.root,"--scan")
    os.remove(C/"docs/letter.txt"); w(C/"docs/work/d1.txt","doc 1, the third version"); cli("backup",DB,r.root,"--scan"); r.unplug()
def spare_check():
    print("== the new drive alone, at the letter Red had; in the window: Check it now, then Back up to Red now"); at(S["spare"],S["L"])
    a=S["a"]=App(DB,wait=9); see(a,"f1"); press(a,"Check it now"); time.sleep(9); see(a,"f2-checked")
    press(a,"Back up to Red now"); time.sleep(8); see(a,"f3-backed-up"); main_texts(a)
    for t in ("OK","Close"):
        if a.dialogs(): press(a,t)
    a.close(); time.sleep(1); cli("status",DB)
def both():
    print("== both drives plugged in"); l2=S["red"]; diskpart([f'select vdisk file="{l2.vhd}"',"attach vdisk"]); time.sleep(4)
    n=ps(f"(Get-Partition -DiskNumber (Get-DiskImage '{l2.vhd}').Number | ? DriveLetter).DriveLetter").strip(); print("the old drive is at",n); l2.letters=[n[-1]]
def window():
    a=S["a"]=App(DB,wait=10); see(a,"g1"); press(a,"Not now"); time.sleep(3); a.shot("g2"); main_texts(a)
    a.menu("View->Deleted files..."); time.sleep(3); see(a,"g3-deleted")
    for t in ("Restore",): press(a,t)
    time.sleep(4); see(a,"g4")
    for d in a.dialogs(): 
        if press(a,"Close") or press(a,"Cancel"): time.sleep(1)
    a.shot("g5"); a.close()
def commands():
    e=S["red"].root; cli("restore",DB,"C:/back1","--deleted"); cli("deleted",DB); cli("versions",DB,"docs","letter.txt"); cli("restore-version",DB,"docs","work/d1.txt","2","C:/back2"); cli("restore",DB,"C:/back3","--deleted","--drive",e)
    print(ps(f"Get-ChildItem -Recurse -File {e}BRODALF,{S['spare'].root}BRODALF -Include letter*,d1* | % {{ $_.FullName + '  ' + (Get-FileHash $_.FullName).Hash.Substring(0,16) + '  ' + (Get-Content $_.FullName) }}"))
    print("== the old drive alone"); S["spare"].unplug(); cli("restore",DB,"C:/back4","--deleted")
for f in (setup,spare_check,both,window,commands): step(f)
