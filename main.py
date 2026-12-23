from g import *
import lab
lab.VH=Path("D:/lab-vhd");lab.VH.mkdir(exist_ok=True)
random.seed(9);big=random.randbytes(1<<20)
S=Path("C:/work/Docs");g=None;D={}
for i in range(5000):wr(S/f"d{i%30}/doc {i}.txt",random.randbytes(6000))
for i in range(4):wr(S/f"v{i}.bin",big*500+bytes([i]))
k=ctypes.windll.kernel32;k.CreateFileW.restype=ctypes.c_void_p
X=Drive("DbDisk","ntfs",1000);DB=X.root+"my.brodalf"
cli("new",DB,S,quiet=True);cli("scan",DB,quiet=True)
for n,fs in(("Ann","ntfs"),("Eve","exfat")):
    D[n]=Drive(n,fs,6000);cli("drive",DB,D[n].root,n,quiet=True)
cli("backup",DB,"Eve",quiet=True)
def bk(name): g.act="bk";g.click(125,"big button");time.sleep(.6);g.dlg()
@step("window: database disk pulled in a backup and back")
def _():
    global g
    g=G(DB,3);g.job("scan",60);g.dlg(shot="h-open");g.esc();g.a.shot("h-0");bk("a");time.sleep(2.5);X.unplug();print("db disk pulled")
    for i in range(6):time.sleep(4);g.a.shot(f"dbgone-{i}");g.dlg()
    print("LOG",g.txt(102)[-1500:]);X.plug();print("back");time.sleep(8);g.a.shot("dbback");g.dlg();g.job("goes-on",120);g.a.shot("dbback2");g.dlg();print("LOG",g.txt(102)[-2500:])
@step("window: backup drive pulled mid big file, plugged again")
def _():
    g.esc();g.a.shot("h-1");bk("b");time.sleep(4);D["Ann"].unplug();time.sleep(3);g.a.shot("annpulled");g.dlg();D["Ann"].plug();time.sleep(5);g.a.shot("annback");g.dlg();g.esc();bk("c");g.job("resume",200);g.a.shot("resumed");g.dlg();print("LOG",g.txt(102)[-1800:])
@step("window: write protected, letters swapped, new disk plugged, clone")
def _():
    g.esc();wr(S/"new1.txt","n1");d=D["Ann"];ps(f"Get-Partition -DriveLetter {d.letters[0]} | Get-Disk | Set-Disk -IsReadOnly $true");g.click(107,"Scan now");g.job("scan2",40);bk("wp");g.job("wp",60);g.a.shot("wp");g.dlg();ps(f"Get-Partition -DriveLetter {d.letters[0]} | Get-Disk | Set-Disk -IsReadOnly $false")
    g.esc();a,b=D["Ann"].letters[0],D["Eve"].letters[0];ps(f"Set-Partition -DriveLetter {a} -NewDriveLetter F; Set-Partition -DriveLetter {b} -NewDriveLetter {a}; Set-Partition -DriveLetter F -NewDriveLetter {b}");D["Ann"].letters,D["Eve"].letters=[b],[a];time.sleep(5);g.cmd(752,"Local");g.a.shot("swapped");g.dlg()
    g.esc();N=D["New"]=Drive("Holiday","fat32",900);time.sleep(6);g.a.shot("newdisk");g.dlg();g.esc();N.unplug();time.sleep(3);g.a.shot("newgone")
    D["Eve"].unplug();v2=lab.VH/"clone.vhdx";shutil.copy(D["Eve"].vhd,v2);D["Eve"].plug();time.sleep(3);diskpart([f'select vdisk file="{v2}"',"attach vdisk"]);time.sleep(6);g.a.shot("clone");g.dlg();g.esc();g.a.shot("clone2");print("LOG",g.txt(102)[-1800:]);diskpart([f'select vdisk file="{v2}"',"detach vdisk"]);time.sleep(3)
@step("window: files in use, shadow copy, on C and exFAT")
def _():
    g.esc();p=str(S/"outlook.pst").replace("/","\\");wr(p,b"P"*300000);h=k.CreateFileW(p,0xC0000000,0,None,3,0,None)
    g.click(107,"Scan now");g.job("scan3",60);g.a.shot("inuse");g.dlg();g.esc();g.cmd(719,"in use list",1);g.a.shot("inuse-list");g.dlg();g.esc()
    for i in range(132,144):
        c=g.ctl(i)
        if c and c.is_visible():print("warn button",i,c.window_text())
    print(g.a.texts());k.CloseHandle(ctypes.c_void_p(h))
@step("window: check pulled; database held by another program; languages")
def _():
    g.esc();g.click(109,"Check menu");g.a.shot("chk0");g.a.keys("{DOWN}{ENTER}");time.sleep(1.5);g.a.shot("chk1");g.dlg();g.a.keys("{ENTER}");time.sleep(2.5);D["Ann"].unplug();D["Eve"].unplug();time.sleep(3);g.a.shot("chkpulled");g.dlg();g.esc();g.a.shot("allgone");g.cmd(755,"restore");g.a.shot("rest-allgone");g.end()
    h=k.CreateFileW(DB,0xC0000000,0,None,3,0,None);a=App(DB,9);a.shot("dbheld");print([(w.window_text(),[c.window_text() for c in w.descendants()][:20]) for w in a.dialogs()]);k.CloseHandle(ctypes.c_void_p(h));a.p.kill()
