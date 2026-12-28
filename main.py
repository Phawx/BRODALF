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
def spare_alone_gui():
    print("== the spare alone, at the letter Red had"); at(S["spare"],S["L"])
    shutil.copy(DB,C/"before.brodalf")
    a=S["a"]=App(DB,wait=9); see(a,"b1-open"); main_texts(a)
    for k,t in enumerate(("Not now","No","Close","Cancel")):
        if a.dialogs(): press(a,t); time.sleep(1); see(a,f"b2-{k}")
    a.button("Back up"); time.sleep(6); see(a,"b3-backup")
def gui_menu():
    a=S["a"]
    a.keys("{DOWN}{ENTER}"); time.sleep(7); see(a,"b4"); main_texts(a)
    a.p.kill(); time.sleep(1); cli("status",DB)
def cli_alone():
    print("== the same on the command line"); d2=C/"before.brodalf"
    cli("backup",d2,"--plugged","--scan"); print(ps(f"Get-ChildItem -Recurse -File {S['L']}:\\BRODALF | select FullName | ft -HideTableHeaders -Wrap"))
def lost():
    print("== PC lost, both plugged in"); os.rename(C,"C:/me-lost"); l2=S["red"]; diskpart([f'select vdisk file="{l2.vhd}"',"attach vdisk"]); time.sleep(4)
    n=ps(f"(Get-Partition -DiskNumber (Get-DiskImage '{l2.vhd}').Number | ? DriveLetter).DriveLetter").strip(); print("Red is at",n); l2.letters=[n[-1]]
    cli("recover",S["spare"].root,l2.root,REC); cli("restore",REC,"C:/back1"); cli("restore",REC,"C:/back1"); cli("restore-plan",REC); cli("versions",REC,"docs","thesis.txt")
    print(ps(f"Get-ChildItem -Recurse -File {l2.root}BRODALF -Filter thesis* | % FullName; Get-ChildItem -Recurse -File {S['spare'].root}BRODALF -Filter thesis* | % FullName"))
def gui_restore():
    a=S["a"]=App(REC,wait=9); see(a,"c1-open"); main_texts(a)
    for k,t in enumerate(("Not now","Close","Cancel")):
        if a.dialogs(): press(a,t); time.sleep(1); see(a,f"c2-{k}")
    a.button("Restore..."); time.sleep(4); see(a,"c3-restore"); print(a.texts())
for f in (setup,spare_alone_gui,gui_menu,cli_alone,lost,gui_restore): step(f)
