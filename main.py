from lab import *
import random,hashlib,json,traceback,shutil,msvcrt
W=Path("C:/My Stuff"); W.mkdir(exist_ok=True); H=W/"Home & Co"; DB=W/"my backup.brodalf"
R=random.Random(5)
def w(p,n=None):
    p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(R.randbytes(n or R.choice([10,4000,60000,400000])))
def step(name):
    def d(f):
        print("\n=================",name)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return d
def sh(line,shell="cmd"):
    env=dict(os.environ,PATH=os.path.dirname(CLI)+";"+os.environ["PATH"])
    if shell=="cmd": r=subprocess.run("cmd /s /c \"chcp 65001 >nul & "+line+"\"",stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=env)
    else: r=subprocess.run(["powershell","-NoProfile","-Command","[Console]::OutputEncoding=[Text.Encoding]::UTF8; "+line+"; exit $LASTEXITCODE"],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=env)
    print(f"{shell}> {line}\n{r.stdout.decode('utf-8','replace').rstrip()}\n[exit {r.returncode}]\n")
for d in ("Docs","Work","Mail"):
    for i in range(20): w(H/d/f"file {i:02}.txt")
w(H/"Mail"/"outlook.pst",3_000_000)
red=Drive("Red",mb=2000); blue=Drive("Blue",fs="exfat",mb=900)
@step("setup, quoting")
def _():
    cli("new",DB,H); cli("scan",DB); cli("drive",DB,red.root,"Red & Co"); cli("drive",DB,blue.root,"Blue")
    sh('brodalf-cli backup "C:\\My Stuff\\my backup.brodalf" "'+red.root+'"'); sh('brodalf-cli backup "C:\\My Stuff\\my backup.brodalf" "Red & Co"'); sh('brodalf-cli backup "C:\\My Stuff\\my backup.brodalf" "'+blue.root+'" --json'); sh("brodalf-cli need 'C:\\My Stuff\\my backup.brodalf'","ps"); sh("brodalf-cli backup 'C:\\My Stuff\\my backup.brodalf' '"+blue.root+"'","ps")
    sh("cd /d \"C:\\My Stuff\" & brodalf-cli need \"my backup\" & brodalf-cli need \"my backup.brodalf\"")
@step("a mail file locked the way Outlook locks its .pst (byte range), changed since the last scan")
def _():
    p=H/"Mail"/"outlook.pst"; f=open(p,"r+b"); f.write(b"new mail"); f.flush(); f.seek(0); msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,100000)
    r=subprocess.run(["cmd","/c","copy",str(p),"C:\\x.pst"],capture_output=True,text=True); print("Windows' own copy says:",r.stdout,r.stderr)
    time.sleep(1); cli("scan",DB); cli("need",DB); cli("at-risk",DB); cli("backup",DB,"Red & Co"); cli("status",DB,"Red & Co"); cli("scan",DB,"--bitrot")
    cli("scan",DB,"--shadow-copy"); cli("need",DB); cli("backup",DB,"Red & Co","--shadow-copy"); cli("need",DB); cli("backup",DB,"Red & Co","--scan","--shadow-copy"); cli("need",DB)
    a=App(DB,wait=8); a.shot("locked-1"); print(a.texts()[:6000]); a.close()
    f.seek(0); msvcrt.locking(f.fileno(),msvcrt.LK_UNLCK,100000); f.close()
    # the same change, held open without sharing
    h=ctypes.windll.kernel32.CreateFileW(str(p),0xC0000000,0,None,3,0,None); print("handle",h); cli("scan",DB); cli("need",DB); cli("scan",DB,"--shadow-copy"); cli("need",DB); ctypes.windll.kernel32.CloseHandle(h)
    cli("scan",DB); cli("backup",DB,"--plugged"); cli("need",DB)
@step("copies deleted from the plugged-in drive by hand")
def _():
    d=next(x for x in Path(red.root,"BRODALF").iterdir() if x.is_dir() and any(y.is_dir() for y in x.iterdir())); print([x.name for x in d.iterdir()])
    victim=next(x for x in d.iterdir() if x.is_dir() and x.name.startswith("Home")); shutil.rmtree(victim)
    cli("need",DB); cli("status",DB,"Red & Co"); cli("tree",DB); cli("backup",DB,"--plugged"); w(H/"Docs"/"one more.txt"); cli("backup",DB,"--plugged","--scan"); cli("sets",DB); cli("verify",DB,"Red & Co"); red.unplug(); red.plug(); cli("need",DB); cli("backup",DB,"--plugged"); cli("check",DB,"Red & Co"); cli("need",DB); cli("backup",DB,"--plugged"); cli("need",DB)
@step("wiped with nothing short, then full drive")
def _():
    print(ps(f"Format-Volume -DriveLetter {blue.letters[0]} -FileSystem exFAT -NewFileSystemLabel Blue -Force -Confirm:$false"))
    g=Drive("Green",mb=1500); cli("drive",DB,g.root,"Green"); cli("backup",DB,"Green"); cli("need",DB); cli("at-risk",DB); cli("drive",DB,blue.root,"--wiped","Blue","--yes"); cli("need",DB)
    Path(blue.root,"big.bin").write_bytes(b"\0"*(shutil.disk_usage(blue.root).free-512*1048576-3_000_000)); cli("preview",DB,"Blue"); cli("backup",DB,"Blue"); cli("backup",DB,"--plugged"); cli("need",DB); cli("status",DB,"Blue")
