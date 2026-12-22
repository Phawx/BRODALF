from lab import *
import random,hashlib,traceback,shutil,ctypes.wintypes as wt
W=Path("C:/work"); W.mkdir(exist_ok=True); H=W/"Home"; DB=W/"my.brodalf"; R=random.Random(5)
def step(name):
    def d(f):
        print("\n=================",name)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return d
class FD(ctypes.Structure): _fields_=[("a",wt.DWORD),("c",wt.FILETIME),("ac",wt.FILETIME),("w",wt.FILETIME),("sh",wt.DWORD),("sl",wt.DWORD),("r0",wt.DWORD),("r1",wt.DWORD),("n",wt.WCHAR*260),("an",wt.WCHAR*14)]
def listed(p):
    k=ctypes.windll.kernel32; k.FindFirstFileW.restype=ctypes.c_void_p; d=FD(); h=k.FindFirstFileW(str(p),ctypes.byref(d)); k.FindClose(ctypes.c_void_p(h)); return d.sl,((d.w.dwHighDateTime<<32|d.w.dwLowDateTime)-116444736000000000)/1e7
def show(p): s=os.stat(p); l=listed(p); print(f"{p.name}: folder listing size {l[0]} time {time.strftime('%H:%M:%S',time.gmtime(l[1]))} | the file itself, opened: size {s.st_size} time {time.strftime('%H:%M:%S',time.gmtime(s.st_mtime))} | now {time.strftime('%H:%M:%S',time.gmtime())}")
H.mkdir()
for n in ("vm.vhd","app.log","a.txt","b.txt"): (H/n).write_bytes(R.randbytes(200000))
red=Drive("Red",mb=1500); blue=Drive("Blue",mb=1500)
cli("new",DB,H); cli("scan",DB); cli("drive",DB,red.root,"Red"); cli("drive",DB,blue.root,"Blue"); cli("backup",DB,"--plugged"); cli("need",DB)
@step("an ordinary program writing a log with its output redirected, and a program holding a file open")
def _():
    time.sleep(70)
    lf=open(H/"app.log","ab"); p=subprocess.Popen(["ping","-t","127.0.0.1"],stdout=lf)
    f=open(H/"vm.vhd","r+b",buffering=0); f.seek(5000); f.write(b"NEW DATA"*100); time.sleep(61)
    for i in range(3):
        show(H/"vm.vhd"); show(H/"app.log"); cli("scan",DB); cli("need",DB); cli("backup",DB,"--plugged","--scan",quiet=i>0); time.sleep(30)
    for d in (red,blue):
        print(d.label,"holds vm.vhd as it is now:",any(b"NEW DATA" in q.read_bytes() for q in Path(d.root,"BRODALF").rglob("vm*")))
    p.kill(); lf.close(); f.close(); cli("scan",DB); cli("need",DB); cli("backup",DB,"--plugged")
@step("a drive copied to a bigger one with robocopy")
def _():
    big=Drive("Big",mb=2500); r=subprocess.run(["robocopy",red.root,big.root,"/E","/COPY:DAT","/DCOPY:DAT","/XD","System Volume Information","$RECYCLE.BIN","/NFL","/NDL","/NJH"],capture_output=True,text=True); print(r.stdout[-300:])
    cli("status",DB); cli("backup",DB,"--plugged"); cli("drive",DB,big.root,"Big one"); cli("drive",DB,big.root,"Big one","--new"); cli("backup",DB,big.root); cli("need",DB); cli("status",DB); cli("backup",DB,"--plugged"); cli("check",DB,"Red"); cli("need",DB)
    red.unplug(); cli("need",DB); cli("backup",DB,"--plugged"); cli("need",DB); cli("check",DB,"Red"); cli("need",DB)
