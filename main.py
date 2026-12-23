from t import *
random.seed(4)
S=Path("C:/Users/Public/Src/Docs"); DB="C:/Users/Public/fam.brodalf"
def clock(y=0,d=0):
    return ps(f"Set-Date ((Get-Date).AddYears({y}).AddDays({d}))").strip()
k=ctypes.windll.kernel32;k.CreateFileW.restype=ctypes.c_void_p
D={}
@step("setup")
def _():
    print(ps("Stop-Service w32time,vmictimesync -Force; Get-Service w32time,vmictimesync|ft"))
    for i in range(400): wr(S/f"normal/d{i%7}/file {i}.txt",random.randbytes(random.randint(0,20000)),1.6e9+i*1000)
    cli("new",DB,S,quiet=True);cli("scan",DB)
    for n,fs,mb in(("Ann","ntfs",3000),("Fay","fat32",3000)):
        D[n]=Drive(n,fs,mb);cli("drive",DB,D[n].root,n,quiet=True)
    cli("backup",DB,"--plugged")
@step("time zone with FAT32 drive replugged, and FAT32 root")
def _():
    R=D["R"]=Drive("Cam","fat32",1000)
    for i in range(60):wr(R.root+f"DCIM/p{i}.jpg",random.randbytes(9000),1.7e9+i*86400*5)
    cli("add",DB,R.root+"DCIM",quiet=True);cli("scan",DB);cli("backup",DB,"--plugged",quiet=True)
    for tz in("Tokyo Standard Time","Eastern Standard Time"):
        ps(f"tzutil /s '{tz}'");print("TZ",tz);D["Fay"].unplug();D["Fay"].plug();R.unplug();R.plug();cli("need",DB);cli("scan",DB);cli("changed",DB);cli("backup",DB,"--plugged");cli("check",DB,"Fay")
        cli("restore",DB,f"C:/r-{tz[:3]}","--drive",D["Fay"].root,"--root","DCIM");p=f"C:/r-{tz[:3]}/p9.jpg";print("restored mtime",os.path.getmtime(p) if os.path.exists(p) else None,"wanted",1.7e9+9*86400*5,"source now",os.path.getmtime(R.root+"DCIM/p9.jpg"))
    ps("tzutil /s 'UTC'")
@step("clock 6 years ahead, then right again")
def _():
    print(clock(6));wr(S/"future1.txt","f1");cli("scan",DB);cli("backup",DB,"--plugged",quiet=True);cli("check",DB,"Ann");cli("status",DB,"Ann")
    print(clock(-6));print(time.ctime());cli("status",DB);cli("need",DB);cli("drives",DB);cli("verify",DB,"Ann","--days","30")
    print(clock(0,3));print(time.ctime());wr(S/"future2.txt","f2");cli("need",DB);cli("backup",DB,"Ann");cli("backup",DB,"Ann","--scan");cli("need",DB);cli("versions",DB,"Docs","future1.txt");cli("versions",DB,"Docs","future2.txt")
    cli("restore",DB,"C:/rb","--before",time.strftime("%Y-%m-%d"));print(clock(0,-3))
@step("clock 5 years behind")
def _():
    print(clock(-5));wr(S/"past.txt","p");cli("scan",DB);cli("backup",DB,"--plugged",quiet=True);cli("check",DB,"Ann");cli("status",DB,"Ann");cli("need",DB);print(clock(5));cli("need",DB);cli("status",DB,"Ann");cli("verify",DB,"Ann","--days","30")
@step("database locked, readonly, long, unicode")
def _():
    h=k.CreateFileW(DB.replace("/","\\"),0xC0000000,0,None,3,0,None);cli("status",DB);cli("scan",DB);k.CloseHandle(ctypes.c_void_p(h))
    ps(f'attrib +r "{DB}"');cli("status",DB);cli("scan",DB);cli("backup",DB,"Ann");ps(f'attrib -r "{DB}"')
    L="C:/Users/Public/long/"+"/".join(["folder with a long name %d"%i for i in range(12)]);os.makedirs(LP(L));db=L+"/Müller 日本.brodalf"
    cli("new",db,L);cli("scan",db);cli("drive",db,D["Ann"].root,"AnnL");cli("backup",db,"AnnL");cli("restore",db,L+"/rest");cli("export",db,L+"/x.csv");cli("sheet",db,L+"/s.html")
@step("database on a disk pulled in the middle of a backup")
def _():
    X=Drive("DbDisk","ntfs",1000);db=X.root+"my.brodalf"
    for i in range(4000):wr(f"C:/many/f{i%20}/{i}.bin",random.randbytes(8000))
    cli("new",db,"C:/many",quiet=True);cli("scan",db,quiet=True);cli("drive",db,D["Ann"].root,"AnnDb",quiet=True)
    p=subprocess.Popen([CLI,"backup",db,"AnnDb"],stdin=subprocess.DEVNULL,stdout=open("C:/p.txt","wb"),stderr=subprocess.STDOUT);time.sleep(2);X.unplug();t=time.time()
    try:p.wait(40)
    except Exception:print("still waiting after 40 s");
    print(open("C:/p.txt","rb").read().decode("utf8","replace")[-1500:]);X.plug()
    try:p.wait(60)
    except Exception:print("HANG");p.kill()
    print("after replug",time.time()-t,p.returncode,open("C:/p.txt","rb").read().decode("utf8","replace")[-2500:]);cli("status",db);cli("backup",db,"AnnDb");cli("check",db,"AnnDb")
@step("restore targets")
def _():
    F=Drive("FatT","fat32",1000);cli("restore",DB,F.root,"--root","Docs");cmp(S,F.root,"fat root");b="\\\\?\\"+os.path.abspath(S)+"\\odd\\"
    for n in ["trailing dot.","trailing space ","CON","aux.txt","NUL.tar.gz"]:wr(b+n,n)
    wr(S/("n"*250+".txt"),"long")
    cli("scan",DB,quiet=True);cli("backup",DB,"Ann","Fay");cli("restore",DB,F.root+"again","--root","Docs");cmp(S,F.root+"again","odd to fat32")
    L="C:/Users/Public/lr/"+"/".join(["folder with a long name %d"%i for i in range(12)]);cli("restore",DB,L,"--root","Docs","--path","odd");print(os.listdir(LP(L)))
    ps(f'attrib +r "{S}\\normal\\d0\\file 0.txt"');cli("restore",DB,S,"--root","Docs")
@step("root letter swap")
def _():
    R=D["R"];r=R.letters[0];Q=Drive("Other","ntfs",500);q=Q.letters[0];wr(Q.root+"DCIM/other.txt","not yours")
    print(ps(f"Set-Partition -DriveLetter {r} -NewDriveLetter F; Set-Partition -DriveLetter {q} -NewDriveLetter {r}; Set-Partition -DriveLetter F -NewDriveLetter {q}"));cli("scan",DB);cli("roots",DB);cli("need",DB);cli("deleted",DB)
