import time, traceback, threading, ctypes, shutil, random
from lab import *
k=ctypes.WinDLL("kernel32",use_last_error=True); k.CreateFileW.restype=ctypes.c_void_p; k.CreateFileW.argtypes=[ctypes.c_wchar_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p]; k.CloseHandle.argtypes=[ctypes.c_void_p]
def step(f):
    print("\n=====",f.__name__,flush=True)
    try: f()
    except Exception: traceback.print_exc()
def wr(p,b):
    os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"wb").write(b)
def shadow():
    X=Drive("ExRoot","exfat",1000); A=Drive("Ann"); db="C:/work/s.brodalf"; os.makedirs("C:/work",exist_ok=True)
    wr(X.root+"Stuff/lock1.bin",b"ex"*9000); wr("C:/Src2/lockc.bin",b"c"*9000); wr("C:/Src2/free.txt",b"f")
    cli("new",db,"C:/Src2",X.root+"Stuff"); cli("drive",db,A.root,"Ann")
    hs=[k.CreateFileW(p,0xC0000000,0,None,3,0,None) for p in (X.root+"Stuff\\lock1.bin","C:\\Src2\\lockc.bin")]
    cli("scan",db); cli("scan",db,"--shadow-copy"); cli("backup",db,"Ann","--shadow-copy","--scan"); cli("need",db)
    k.CloseHandle(hs[1]); cli("scan",db); [k.CloseHandle(h) for h in hs[:1]]; cli("backup",db,"Ann","--scan"); X.delete(); A.delete()
def old_dates():
    db="C:/work/o.brodalf"; A=Drive("Old"); wr("C:/Src3/a.txt",b"old"); wr("C:/Src3/b.txt",b"now")
    ps("(Get-Item C:/Src3/a.txt).LastWriteTime = [datetime]'1601-06-02'"); cli("new",db,"C:/Src3"); cli("drive",db,A.root,"Old"); cli("backup",db,"Old","--scan"); cli("scan",db); cli("check",db,"Old"); cli("restore",db,"C:/r3")
    print(ps("Get-ChildItem C:/Src3,C:/r3,"+A.root+"BRODALF -Recurse -File | ft FullName,LastWriteTime -Auto | Out-String -Width 200")); cli("backup",db,"Old"); A.delete()
def fat():
    db="C:/work/f.brodalf"; F=Drive("Fatty","fat32",8000); N=Drive("Nate","ntfs",8000); os.makedirs("D:/Src4",exist_ok=True); subprocess.run(["fsutil","file","createnew","D:\\Src4\\big.bin",str(5<<30)]); wr("D:/Src4/s.txt",b"s")
    cli("new",db,"D:/Src4"); cli("drive",db,F.root,"Fatty"); cli("drive",db,N.root,"Nate"); cli("backup",db,"Fatty","Nate","--scan"); F.delete(); N.delete(); shutil.rmtree("D:/Src4")
def pack():
    db="C:/work/p.brodalf"; P=Drive("Packed","ntfs",3000); rnd=random.randbytes(1<<24)
    for i in range(6): wr(f"D:/Src5/photo{i}.jpg",b"".join(rnd[j:]+rnd[:j]+b"" for j in (random.randrange(1<<24) for _ in range(25))))
    for i in range(3000): wr(f"D:/Src5/t{i//100}/note{i}.txt",(f"line {i} of a text that repeats\n"*random.randrange(1,1500)).encode())
    for i in range(300): wr(f"D:/Src5/s{i//100}/small{i}.jpg",rnd[i*50000:i*50000+random.randrange(200000)])
    wr("D:/Src5/log.txt",b"a log line that is the same again and again\n"*4000000)
    cli("new",db,"D:/Src5"); cli("drive",db,P.root,"Packed"); cli("compress",db,"Packed","on"); fr=lambda:print("   free MB",shutil.disk_usage(P.root).free/1e6)
    fr(); t=time.time(); cli("backup",db,"Packed","--scan"); print("took",time.time()-t); fr()
    print(ps(f"compact /s:{P.root}BRODALF /i /q | Select -Last 4")); cli("check",db,"Packed"); P.unplug(); P.plug(); fr(); cli("restore",db,"D:/r5"); print("fc:",subprocess.run(["robocopy","D:\\Src5","D:\\r5","/E","/L","/NJH","/NDL","/NP"],capture_output=True,text=True).stdout[-900:])
    th=threading.Thread(target=lambda: print(cli("compress",db,"Packed","off"))); th.start(); time.sleep(4); P.unplug(); th.join(); P.delete()
def window():
    S=Path("C:/work/code"); DB="C:/work/a.brodalf"
    for i in range(40000):
        d=S/f"pkg{i//50}"; d.mkdir(parents=True,exist_ok=True) if i%50==0 else None; (d/f"__init__{i%50}.py").touch()
    d1=Drive("Red"); cli("new",DB,S); cli("drive",DB,d1.root,"Red"); cli("backup",DB,d1.root,"--scan")
    for j in range(2):
        t=time.time(); r=cli("restore",DB,"C:/back1",quiet=True,timeout=900); print("RESTORE of 40,000 empty:",round(time.time()-t,1),"s, exit",r[0],r[1][-300:])
    u=ctypes.windll.user32
    def hung(w):
        r=ctypes.c_ulonglong(); return not u.SendMessageTimeoutW(ctypes.c_void_p(w),0,0,0,0x2,1000,ctypes.byref(r))
    app=App(DB,wait=12); app.shot("1-open"); h=app.win.handle
    threading.Thread(target=lambda: step(lambda: app.menu("Tools->Restore what is selected..."))).start()
    time.sleep(4); Path('C:/back1x').mkdir(exist_ok=True); app.keys("C:\\back1{ENTER}"); time.sleep(1.5)
    for w in app.dialogs():
        try: app.button('Choose this folder',w)
        except Exception as e: print(e)
    t=time.time(); was=None
    for i in range(60):
        x=hung(h); 
        if x!=was: print(round(time.time()-t,1),"s: window","NOT RESPONDING" if x else "answers"); was=x
        if i in (0,1,2,4,8,30): app.shot(f"4-at-{i}"); print([(w.window_text(),app.texts(w)[:1500]) for w in app.dialogs()])
        time.sleep(1)
    app.shot("5-end"); app.close(); d1.delete()
def tests():
    for e in sorted((HERE/"t").glob("*.exe")):
        t=time.time()
        try: r=subprocess.run([str(e)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=300); print("TEST",e.name,"exit",r.returncode,round(time.time()-t,1),"s",r.stdout.decode("utf8","replace")[-300:].strip() if r.returncode else "",flush=True)
        except subprocess.TimeoutExpired: print("TEST",e.name,"TIMEOUT",flush=True)
for f in (tests,window): step(f)
