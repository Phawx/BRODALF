from util import *
S={}
REC=Path("C:/rec.brodalf")
def at(d,l):
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(4)
    ps(f"$n=(Get-DiskImage '{d.vhd}').Number; $p=Get-Partition -DiskNumber $n | ? Type -ne Reserved | select -Last 1; if($p.DriveLetter -ne '{l}'){{ Set-Partition -InputObject $p -NewDriveLetter {l} }}")
    d.letters=[l]; d._wait(True); time.sleep(1)
def setup():
    mk(8); r=S["red"]=Drive("RED",mb=1300); S["L"]=r.letters[0]
    cli("new",DB,C/"docs",C/"photos",quiet=True); cli("option",DB,"reserve_mb","64",quiet=True); cli("scan",DB,quiet=True)
    cli("drive",DB,r.root,"Red",quiet=True); cli("backup",DB,r.root)
    s=S["spare"]=Drive("SPARE",mb=2600)
    x=subprocess.run(["robocopy",r.root,s.root,"/E","/COPY:DAT","/DCOPY:DAT","/XD","System Volume Information","$RECYCLE.BIN"],capture_output=True,text=True); print(x.stdout[-600:])
    s.unplug()
    w(C/"docs/thesis.txt","the final thesis"); w(C/"docs/work/d1.txt","doc 1 rewritten after the spare was made")
    cli("backup",DB,r.root,"--scan"); r.unplug()
def spare_check():
    print("== the spare alone, at the letter Red had; the window's first button is pressed: Check it now"); at(S["spare"],S["L"])
    a=S["a"]=App(DB,wait=9); see(a,"d1"); press(a,"Check it now"); time.sleep(9); see(a,"d2-checked"); main_texts(a)
    for t in ("OK","Close"):
        if a.dialogs(): press(a,t)
    a.p.kill(); time.sleep(1)
def accident():
    print("== the docs folder is lost on the PC; both drives are plugged in"); os.rename(C/"docs","C:/docs-lost")
    l2=S["red"]; diskpart([f'select vdisk file="{l2.vhd}"',"attach vdisk"]); time.sleep(4)
    n=ps(f"(Get-Partition -DiskNumber (Get-DiskImage '{l2.vhd}').Number | ? DriveLetter).DriveLetter").strip(); print("Red is at",n); l2.letters=[n[-1]]
    shutil.copy(DB,C/"copy.brodalf")
    cli("restore",C/"copy.brodalf","C:/back1","--root","docs"); cli("restore",C/"copy.brodalf","C:/back1","--root","docs")
    cli("restore",C/"copy.brodalf","C:/back2","--root","docs","--drive",l2.root); cli("versions",C/"copy.brodalf","docs","thesis.txt")
    print(ps(f"Get-ChildItem -Recurse -File {l2.root}BRODALF,{S['spare'].root}BRODALF -Filter thesis* | % FullName"))
def window():
    a=S["a"]=App(DB,wait=10); see(a,"e1")
    for i in range(3):
        if any("copy of another" in x for d in a.dialogs() for x in [c.window_text() for c in a.uia(d).descendants()]): press(a,"Not now"); time.sleep(2)
    see(a,"e2"); press(a,"Restore it from my backup drives"); time.sleep(5); see(a,"e3")
    for k in range(4):
        if not a.dialogs(): break
        for t in ("Restore","Yes","OK","Close"):
            if press(a,t): break
        time.sleep(6); see(a,f"e4-{k}")
    main_texts(a); a.shot("e9")
def end(): S["a"].p.kill(); print(ps("Get-ChildItem -Recurse C:\\me\\docs -File | % FullName"))
for f in (setup,spare_check,accident,window,end): step(f)
