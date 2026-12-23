from t import *
S=Path("C:/Users/Public/Src/Docs"); DB="C:/Users/Public/fam.brodalf"
D={}
@step("setup files")
def _():
    random.seed(1)
    for i in range(300): wr(S/f"normal/d{i%7}/file {i}.txt",random.randbytes(random.randint(0,20000)),1.6e9+i*1000)
    wr(S/("deep/"+"/".join(["a long folder name number %02d"%i for i in range(20)])+"/end of it.txt"),"deep")
    wr(S/("n"*250+".txt"),"long name")
    b="\\\\?\\"+os.path.abspath(S)+"\\odd\\"
    for n in ["trailing dot.","trailing space ","CON","aux.txt","NUL.tar.gz","COM1","emoji 😀🎉.txt","cafe\u0301 nfd.txt","caf\u00e9 nfd.txt","日本語のファイル.docx","العربية.txt","a.v2.txt","a.txt","100%.txt","&^!()'`;,.txt","-dash.txt","--json","#hash.txt"," leading.txt",".gitignore","x\u200by.txt","rtl\u202egpj.exe","x.brodalf-tmp","y.bdenc","READ ME.txt","BRODALF.media","lone\ud800.txt","desktop.ini","…ellipsis….txt","ß.txt","İ.txt"]:
        try: wr(b+n,"content of "+ascii(n))
        except Exception as e: print("cannot make",ascii(n),e)
    # case-sensitive folder
    os.makedirs(S/"cs",exist_ok=True); print(ps(f'fsutil file setCaseSensitiveInfo "{S}\\cs" enable'))
    for n in("Read.txt","READ.txt","read.txt"): wr("\\\\?\\"+os.path.abspath(S)+"\\cs\\"+n,"case "+n)
    wr(S/"att/ro.txt","ro");wr(S/"att/hidden.txt","hid");wr(S/"att/sys.txt","sys");wr(S/"att/empty.txt","")
    ps(f'attrib +r "{S}\\att\\ro.txt"; attrib +h "{S}\\att\\hidden.txt"; attrib +h +s "{S}\\att\\sys.txt"; attrib +h "{S}\\att"')
    wr(S/"ads/photo.jpg","main"); open(str(S/"ads/photo.jpg")+":notes","w").write("a stream"); open(str(S/"ads/photo.jpg")+":Zone.Identifier","w").write("[ZoneTransfer]\nZoneId=3")
    os.link(S/"ads/photo.jpg",S/"ads/hardlink.jpg")
    os.makedirs("C:/Users/Public/Elsewhere/sub",exist_ok=True); wr("C:/Users/Public/Elsewhere/sub/outside.txt","outside")
    subprocess.run(["cmd","/c","mklink","/J",str(S/"junction").replace("/","\\"),"C:\\Users\\Public\\Elsewhere"])
    subprocess.run(["cmd","/c","mklink","/D",str(S/"dirlink").replace("/","\\"),"C:\\Users\\Public\\Elsewhere"])
    subprocess.run(["cmd","/c","mklink",str(S/"filelink.txt").replace("/","\\"),"C:\\Users\\Public\\Elsewhere\\sub\\outside.txt"])
    os.makedirs(S/"empty dir/inner empty",exist_ok=True)
    wr(S/"efs/secret.txt","efs text"); print(subprocess.run(["cipher","/e",str(S/"efs/secret.txt").replace("/","\\")],capture_output=True,text=True).stdout)
    wr(S/"times/old.txt","old",-1e9); wr(S/"times/future.txt","fut",4e9);wr(S/"times/y1601.txt","z")
    ps(f'(Get-Item "{S}\\times\\y1601.txt").LastWriteTimeUtc=[DateTime]"1601-01-02"')
    wr(S/"acl/denied.txt","no one"); print(ps(f'icacls "{S}\\acl\\denied.txt" /deny "Everyone:(RD)"'))
    # sparse 5 GB
    p=str(S/"big/sparse5g.vhd").replace("/","\\");wr(p,b"start");subprocess.run(["fsutil","sparse","setflag",p]);
    with open(p,"r+b") as f:f.seek(5*1024**3);f.write(b"the end")
    subprocess.run(["fsutil","sparse","queryrange",p])
@step("db + scan")
def _():
    cli("new",DB,S); cli("scan",DB); cli("roots",DB)
@step("drives")
def _():
    for n,fs,mb in(("Ann","ntfs",8000),("Eve","exfat",12000),("Fay","fat32",8000),("Rex","refs",9000)):
        try:D[n]=Drive(n,fs,mb);cli("drive",DB,D[n].root,n)
        except Exception:traceback.print_exc(file=sys.stdout)
@step("backup plugged")
def _():
    t=time.time();cli("backup",DB,"--plugged");print("took",time.time()-t)
    cli("need",DB);cli("at-risk",DB);cli("drives",DB)
    for n,d in D.items():
        print(n,ps(f"Get-ChildItem -Recurse -Force -Name '{d.root}BRODALF' | Select-Object -First 5"))
@step("byte compare on drives")
def _():
    want=sorted(set(tree(S).values()));
    for n,d in D.items():
        have=set(tree(d.root+"BRODALF").values()); src=tree(S)
        print(n,"source files with no identical copy:",[ascii(k) for k,v in src.items() if v not in have])
@step("check")
def _():
    for n in D: cli("check",DB,n)
@step("restore from each")
def _():
    for n,d in D.items():
        for m in D:
            if m!=n: D[m].unplug()
        r=f"C:/Users/Public/rest-{n}"; t=time.time();cli("restore",DB,r); print("took",time.time()-t)
        cmp(S,r,n)
        print(ps(f'attrib "{r}\\att\\*" ; attrib "{r}\\att"; Get-Item "{r}\\ads\\photo.jpg" -Stream * | Select Stream,Length | ft -auto; dir "{r}\\times" | select Name,LastWriteTimeUtc|ft -auto; dir -Force "{r}"|select Name,Mode|ft -auto; fsutil sparse queryrange "{r}\\big\\sparse5g.vhd"'))
        shutil.rmtree("\\\\?\\"+os.path.abspath(r),ignore_errors=True,)
        for m in D:
            if m!=n: D[m].plug()
@step("locked file + shadow")
def _():
    p=str(S/"locked/outlook.pst").replace("/","\\");wr(p,b"P"*500000)
    k=ctypes.windll.kernel32;k.CreateFileW.restype=ctypes.c_void_p
    h=k.CreateFileW(p,0xC0000000,0,None,3,0,None); print("handle",h)
    f=open(S/"normal/d0/file 0.txt","r+b")
    import msvcrt; msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,10)
    cli("scan",DB);cli("need",DB);cli("backup",DB,"Ann");
    cli("backup",DB,"Ann","Eve","--shadow-copy","--scan"); cli("need",DB); cli("at-risk",DB)
    print(ps("vssadmin list shadows"))
    k.CloseHandle(ctypes.c_void_p(h)); f.close(); cli("scan",DB); cli("need",DB)
@step("write protected")
def _():
    d=D["Ann"]; wr(S/"new after.txt","new")
    print(ps(f"Get-Partition -DriveLetter {d.letters[0]} | Get-Disk | Set-Disk -IsReadOnly $true"))
    cli("backup",DB,"Ann","--scan"); cli("check",DB,"Ann");cli("status",DB,"Ann")
    cli("restore",DB,"C:/Users/Public/rwp","--path","Docs/new after.txt")
    print(ps(f"Get-Partition -DriveLetter {d.letters[0]} | Get-Disk | Set-Disk -IsReadOnly $false")); cli("backup",DB,"Ann")
@step("swap letters")
def _():
    a,b=D["Ann"].letters[0],D["Eve"].letters[0]
    print(ps(f"Set-Partition -DriveLetter {a} -NewDriveLetter F; Set-Partition -DriveLetter {b} -NewDriveLetter {a}; Set-Partition -DriveLetter F -NewDriveLetter {b}"))
    D["Ann"].letters,D["Eve"].letters=[b],[a]
    cli("drives",DB); cli("backup",DB,a+":\\"); wr(S/"after swap.txt","as"); cli("backup",DB,"Ann","--scan"); print(os.listdir(b+":\\BRODALF"))
@step("time zone and clock")
def _():
    print(ps("tzutil /g; Get-Date"))
    for tz in("Tokyo Standard Time","Hawaiian Standard Time"):
        ps(f"tzutil /s '{tz}'"); cli("scan",DB);cli("preview",DB,"Fay");cli("check",DB,"Fay")
    ps("tzutil /s 'UTC'")
    print(ps("Set-Date (Get-Date).AddYears(-1)")); cli("status",DB); wr(S/"past.txt","past"); cli("backup",DB,"Eve","--scan"); cli("need",DB);cli("status",DB)
    print(ps("Set-Date (Get-Date).AddYears(1)")); cli("status",DB);cli("need",DB)
