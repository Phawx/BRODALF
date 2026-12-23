from t import *
import lab
lab.VH=Path("D:/lab-vhd");lab.VH.mkdir(exist_ok=True)
print(ps("Get-PSDrive -PSProvider FileSystem | ft Name,Used,Free; Get-CimInstance Win32_Processor | select Name,NumberOfLogicalProcessors|ft; (Get-CimInstance Win32_OperatingSystem).TotalVisibleMemorySize; Get-MpComputerStatus | select RealTimeProtectionEnabled"))
S="C:\\Src\\Home";DB="C:\\Src\\big.brodalf"
rb=random.Random(5)
pool=rb.randbytes(1<<22)
def mk(i,d):
    n=int(rb.expovariate(1/9000))+20;o=(i*7919)%(1<<21)
    with open(d,"wb",0) as f:f.write(pool[o:o+n]+str(i).encode())
@step("make 100k + 50k")
def _():
    k=0
    for a in range(12):
        for b in range(50):
            d=f"{S}\\tree\\proj{a}\\folder {b}";os.makedirs(d)
            for c in range(100):mk(k,f"{d}\\document {c}.dat");k+=1
    print("100k at",time.time()-T0)
    os.makedirs(S+"\\onefolder")
    for c in range(40000):mk(k,f"{S}\\onefolder\\IMG_{c:06d}.jpg");k+=1
@step("two big 4GB real, one 10GB")
def _():
    os.makedirs(S+"\\video")
    for j,g in(("a",3),):
        with open(f"{S}\\video\\{j}.mp4","wb") as f:
            for x in range(g*256): f.write(pool[(x*4096)%65536:]+(b"%08d"%x)*(((x*4096)%65536)//8))
    for x in os.scandir(S+"\\video"):print(x.name,x.stat().st_size)
D=[]
@step("scan")
def _():
    tcli("new",DB,S);tcli("scan",DB);tcli("scan",DB);print("db",os.path.getsize(DB)/1e6)
    t=time.time();n=b=0
    for d,ds,fs in os.walk(S):
        for f in fs:
            n+=1
            with open(d+"\\"+f,"rb",0) as h:
                while x:=h.read(1<<20):b+=len(x)
    print(f"PLAIN READ {n} files {b/1e9:.2f}GB {time.time()-t:.1f}s")
@step("robocopy base")
def _():
    r=Drive("Robo","ntfs",12000)
    for mt in ("/MT:1",):
        t=time.time();subprocess.run(["robocopy",S,r.root+"x"+mt[-1],"/E","/NFL","/NDL","/NP","/NJH","/R:0",mt,"/COPY:DT","/XD","video"],capture_output=True);print("ROBO small",mt,time.time()-t)
    t=time.time();subprocess.run(["robocopy",S+"\\video",r.root+"v","/E","/NFL","/NP","/R:0","/MT:1"],capture_output=True);print("ROBO video",time.time()-t)
    t=time.time();n=0
    for d,ds,fs in os.walk(r.root+"x1"):
        for f in fs:
            with open(d+"\\"+f,"rb",0) as h:n+=len(h.read())
    print("PLAIN READ of robo copy (cached maybe)",time.time()-t)
    r.delete()
@step("backup")
def _():
    for n in "One","Two": D.append(Drive(n,"ntfs",12000));tcli("drive",DB,D[-1].root,n)
    tcli("preview",DB,"One");tcli("need",DB)
    tcli("backup",DB,"One",show=1500);tcli("backup",DB,"One")
    tcli("check",DB,"One",show=1500)
    tcli("backup",DB,"Two");print(ps("Get-PSDrive C,D|ft Name,Free"))
@step("commands")
def _():
    for a in (["status"],["drives"],["need"],["at-risk"],["pending"],["pending","--all"],["sets"],["roots"],["tree"],["search","IMG_0123"],["search","document"],["versions","Home","onefolder/IMG_000001.jpg"],["restore-plan"],["largest"],["old-versions"],["changed"],["deleted"],["preview","One"],["preview","Two"],["stars"],["leftovers","One"],["option"]):
        tcli(a[0],DB,*a[1:],show=300)
    tcli("export",DB,"C:\\Src\\x.csv");tcli("sheet",DB,"C:\\Src\\s.html")
@step("changes: edit 200, move a folder, delete 5k")
def _():
    for c in range(200):
        with open(f"{S}\\onefolder\\IMG_{c:06d}.jpg","ab") as f:f.write(b"x")
    os.rename(S+"\\tree\\proj3",S+"\\tree\\proj3 renamed");shutil.rmtree(S+"\\tree\\proj4")
    tcli("scan",DB);tcli("preview",DB,"One");tcli("backup",DB,"One");tcli("scan",DB);tcli("deleted",DB,show=300)
@step("restore")
def _():
    tcli("restore",DB,"C:\\Src\\restored",show=1500)
    t=time.time();cmp(S,"C:\\Src\\restored");print("cmp",time.time()-t)
    tcli("restore",DB,"C:\\Src\\r2","--path","Home/onefolder/IMG_000100.jpg")
    t=time.time();shutil.rmtree("C:\\Src\\restored");print("rmtree",time.time()-t)
@step("verify/unread/recover")
def _():
    tcli("verify",DB,"One","--unread");tcli("recover",D[1].root,"C:\\Src\\rec.brodalf");tcli("scan","C:\\Src\\rec.brodalf");tcli("scan",DB,"--bitrot")
print("END",time.time()-T0)
