from util import *
S="C:\\work\\Docs"; DB="C:\\work\\my.brodalf"
def mk():
    os.makedirs(S)
    w(S+"\\plain.txt","hello"); w(S+"\\Letters\\a.txt","a"*5000)
    w(S+"\\empty.bin",b"")
    deep=S; 
    for i in range(12): deep+="\\"+("dir%02d_"%i)+"x"*30
    w(deep+"\\deep file.txt","deep"); print("deep len",len(deep))
    w(S+"\\"+"n"*250+".txt","long name")
    w(S+"\\odd\\trailing dot.","td"); w(S+"\\odd\\trailing dot","td-no")
    w(S+"\\odd\\trailing space ","ts"); w(S+"\\odd\\folder.\\in.txt","fdot")
    w(S+"\\odd\\folder\\in.txt","fnodot")
    w(S+"\\odd\\CON","con"); w(S+"\\odd\\nul.txt","nul"); w(S+"\\odd\\com1.log","com1"); w(S+"\\odd\\aux\\x.txt","aux dir")
    w(S+"\\odd\\ leading space.txt","ls")
    w(S+"\\odd\\emoji \U0001F600\U0001F468\u200d\U0001F469.txt","emoji")
    w(S+"\\odd\\lone \ud83d x.txt","lone surrogate"); w(S+"\\odd\\lone \ud83e x.txt","lone surrogate 2")
    w(S+"\\odd\\caf\u00e9.txt","nfc"); w(S+"\\odd\\cafe\u0301.txt","nfd")
    w(S+"\\odd\\\u65e5\u672c\u8a9e\\\u0424\u0430\u0439\u043b.txt","jp ru"); w(S+"\\odd\\\u05e9\u05dc\u05d5\u05dd.txt","he")
    w(S+"\\odd\\pc%41nt & ^ ! 'q' `$x;.txt","punct"); w(S+"\\odd\\\u2028ls.txt","linesep"); w(S+"\\odd\\ctrl\x7f.txt","del")
    print(ps(f"New-Item -ItemType Directory '{S}\\case' | Out-Null; fsutil file setCaseSensitiveInfo '{S}\\case' enable"))
    w(S+"\\case\\Readme.txt","upper"); w(S+"\\case\\readme.txt","lower"); w(S+"\\case\\README.TXT","all")
    os.makedirs(LP+S+"\\case\\Sub"); 
    try: os.makedirs(LP+S+"\\case\\sub"); w(S+"\\case\\Sub\\f.txt","Sub"); w(S+"\\case\\sub\\f.txt","sub")
    except Exception as e: print("case sub",e)
    w(S+"\\attr\\hidden.txt","hid"); w(S+"\\attr\\system.txt","sys"); w(S+"\\attr\\ro.txt","ro")
    print(ps(f"attrib +h {S}\\attr\\hidden.txt; attrib +s +h {S}\\attr\\system.txt; attrib +r {S}\\attr\\ro.txt"))
    w(S+"\\ads.txt","main"); 
    with open(S+"\\ads.txt:extra","w") as f: f.write("stream data")
    with open(S+"\\ads.txt:Zone.Identifier","w") as f: f.write("[ZoneTransfer]\nZoneId=3")
    w(S+"\\links\\orig.txt","hardlinked"); os.link(S+"\\links\\orig.txt",S+"\\links\\second.txt")
    w("C:\\outside\\o.txt","outside")
    print(ps(f"cmd /c mklink /J {S}\\links\\junc C:\\outside; cmd /c mklink {S}\\links\\sym.txt C:\\outside\\o.txt; cmd /c mklink /D {S}\\links\\symd C:\\outside"))
    w(S+"\\comp\\c.txt","compress me "*50000); print(ps(f"compact /c {S}\\comp\\c.txt | Select -Last 3"))
    print(ps(f"compact /c /exe:lzx {S}\\Letters\\a.txt | Select -Last 3"))
    w(S+"\\efs\\secret.txt","efs secret"); print(ps(f"cipher /e {S}\\efs\\secret.txt"))
    # sparse 6 GB with little data
    print(ps(f"fsutil file createnew {S}\\sparse.vhd 0; fsutil sparse setflag {S}\\sparse.vhd"))
    with open(S+"\\sparse.vhd","r+b") as f: f.write(b"start"); f.seek(5*1024**3); f.write(b"end")
    os.utime(S+"\\plain.txt",(100000000,100000000)); 
    w(S+"\\times\\y1960.txt","old"); print(ps(f"(Get-Item {S}\\times\\y1960.txt).LastWriteTime='1960-05-05'"))
    w(S+"\\times\\y2110.txt","fut"); print(ps(f"(Get-Item {S}\\times\\y2110.txt).LastWriteTime='2110-05-05'"))
    w(S+"\\times\\y1601.txt","1601"); print(ps(f"(Get-Item {S}\\times\\y1601.txt).LastWriteTimeUtc=[datetime]::FromFileTimeUtc(0)"))
    w(S+"\\times\\dst.txt","dst"); print(ps(f"(Get-Item {S}\\times\\dst.txt).LastWriteTime='2026-07-01 12:00:01'"))
    w(S+"\\noperm\\np.txt","np"); w(S+"\\noread.txt","nr")
    print(ps(f"icacls {S}\\noperm /inheritance:r /deny 'Everyone:(RX)'; icacls {S}\\noread.txt /deny 'Everyone:(R)'"))
    os.makedirs(S+"\\emptyfolder\\inner")
step("make files",mk)
step("new",lambda:(cli("new",DB,S),cli("scan",DB),cli("scan",DB),cli("roots",DB)))
D={}
for n,fs,mb in (("Blue","ntfs",3000),("Exf","exfat",3000),("Fatty","fat32",3000),("Refs","refs",6000)):
    def mkd(n=n,fs=fs,mb=mb):
        D[n]=Drive(n,fs=fs,mb=mb); cli("drive",DB,D[n].root,n+" drive")
    step("drive "+n,mkd)
for n in list(D):
    def bk(n=n):
        cli("preview",DB,D[n].root); cli("backup",DB,D[n].root); held(D[n].root,S); cli("check",DB,D[n].root)
        r=f"C:\\rest-{n}"; cli("restore",DB,r,"--drive",D[n].root); cmp(S,r)
        print(ps(f"cmd /c dir /r {r}\\ads.txt; attrib {r}\\attr\\*; Get-Item {r}\\sparse.vhd | select Attributes; fsutil sparse queryrange {r}\\sparse.vhd"))
        shutil.rmtree(LP+r,ignore_errors=True)
        cli("backup",DB,D[n].root)
    step("backup "+n,bk)
step("state",lambda:[cli(c,DB) for c in ("need","at-risk","status","drives","sets")])
step("tree fat",lambda:[print(ascii(k),v[:1] if isinstance(v,tuple) else v) for k,v in tree(D["Fatty"].root).items() if ".brodalf" not in k])
def tz():
    print(ps("tzutil /g; tzutil /s 'Tokyo Standard Time'; tzutil /g")); cli("scan",DB)
    for n in D: cli("backup",DB,D[n].root); cli("check",DB,D[n].root)
    print(ps("tzutil /s 'Pacific Standard Time'; w32tm /query /status; Set-Date (Get-Date).AddMonths(-8); Get-Date")); 
    w(S+"\\backthen.txt","clock back"); cli("scan",DB); cli("backup",DB,D["Fatty"].root); cli("check",DB,D["Fatty"].root); cli("verify",DB,D["Fatty"].root); cli("status",DB)
    print(ps("Set-Date (Get-Date).AddMonths(8); tzutil /s 'UTC'; Get-Date")); cli("scan",DB); cli("backup",DB,D["Fatty"].root); cli("status",DB); cli("versions",DB,"Docs","backthen.txt")
step("tz and clock",tz)
def rec():
    cli("recover",D["Fatty"].root,"C:\\work\\rec.brodalf"); cli("drives","C:\\work\\rec.brodalf"); cli("scan","C:\\work\\rec.brodalf")
step("recover",rec)
