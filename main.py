from g import *
import lab
lab.VH=Path("D:/lab-vhd");lab.VH.mkdir(exist_ok=True)
random.seed(9);big=random.randbytes(1<<20)
S=Path("C:/work/Docs")
@step("stories on Windows")
def _():
    global SP
    os.makedirs("D:/st",exist_ok=True)
    shutil.copy(HERE/"tp.exe","D:/st/tp.exe")
    SP=[(s,subprocess.Popen(["D:/st/tp.exe","-n","stories"],env=dict(os.environ,BRODALF_PAGEFILE_STORIES="250",BRODALF_PAGEFILE_SEED=str(s)),stdout=open(f"D:/st/{s}.txt","wb"),stderr=subprocess.STDOUT,cwd="D:/st")) for s in(31,32)]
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
    g.act="check";g.a.button("Check drive");time.sleep(.6);g.dlg();w=g.a.dialogs()
    if w:g.a.button("Check every copy",w[0])
    time.sleep(1.5);g.a.shot("check-run");gone("check");back("check");g.esc()
@step("window: scan, database disk pulled")
def _():
    for i in range(6):wr(S/f"w{i}.bin",big*500+bytes([i+9]))
    g.a.button("Scan now");time.sleep(.8);g.a.shot("scan-run");gone("scan");back("scan");g.esc()
@step("window: backup, database disk pulled")
def _():
    g.click(125,"big button");time.sleep(1);g.dlg();time.sleep(2);g.a.shot("bk-run");gone("bk");back("bk");g.esc()
@step("window: idle")
def _():
    gone("idle");back("idle");g.esc();g.end()
@step("after")
def _():
    cli("status",DB);cli("check",DB,"Ann")
@step("stories' end")
def _():
    for s,p in SP:
        try:r=p.wait(700)
        except Exception:r="still running";p.kill()
        print("seed",s,"exit",r,open(f"D:/st/{s}.txt","rb").read().decode("utf8","replace")[-1500:])
