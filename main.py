from g import *
import lab
lab.VH=Path("D:/lab-vhd");lab.VH.mkdir(exist_ok=True)
random.seed(9);big=random.randbytes(1<<20)
S=Path("C:/work/Docs")
for i in range(1000):wr(S/f"d{i%30}/doc {i}.txt",random.randbytes(6000))
for i in range(5):wr(S/f"v{i}.bin",big*400+bytes([i]))
X=Drive("DbDisk","ntfs",1500);DB=X.root+"my.brodalf"
A=Drive("Ann","ntfs",9000)
cli("new",DB,S,quiet=True);cli("scan",DB,quiet=True);cli("drive",DB,A.root,"Ann",quiet=True);cli("backup",DB,"Ann")
g=G(DB,3);g.job("scan",60);g.dlg();g.esc()
def back(n):
    X.plug();print("back");time.sleep(5);g.a.shot(n+"-back");g.dlg();g.job(n+"-goes-on",300);g.a.shot(n+"-end");g.dlg();print("LOG",g.txt(102)[-1600:])
def gone(n):
    X.unplug();time.sleep(2.5);g.a.shot(n+"-gone");g.dlg()
@step("window: check, database disk pulled")
def _():
    g.act="check";g.a.button("Check drive");time.sleep(.6);g.a.shot("check-menu");g.dlg();g.a.keys("{DOWN}{ENTER}");time.sleep(.8);g.a.shot("check-ask");g.dlg()
    for w in g.a.dialogs():
        try:g.a.button("Check every copy",w)
        except Exception as x:print(x)
    time.sleep(1.5);g.a.shot("check-run");gone("check");back("check");g.esc()
g.end()
@step("after")
def _():
    cli("status",DB);cli("check",DB,"Ann")
