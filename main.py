from util import *
import mmap, msvcrt
BASE=str(HERE/"base-cli.exe"); MINE=CLI
def run(exe,*a):
    t=time.perf_counter(); r=subprocess.run([exe,*a],capture_output=True); return time.perf_counter()-t, r.returncode, (r.stdout+r.stderr).decode("utf-8","replace").strip().splitlines()
def setup(name, files, fs="ntfs", src=None):
    S=src or f"C:\\work\\{name}\\src"; DB=f"C:\\work\\{name}\\my.brodalf"
    os.makedirs(f"C:\\work\\{name}",exist_ok=True)
    for k,v in files.items(): w(S+"\\"+k,v)
    cli("new",DB,S)
    return S,DB
D={}
def drives():
    D["r"]=Drive("Red",mb=3000); D["b"]=Drive("Blue",fs="exfat",mb=3000)
def add(DB):
    cli("drive",DB,D["r"].root,"Red","--new",inp="y\n"); cli("drive",DB,D["b"].root,"Blue","--new",inp="y\n")
def openfiles():
    S,DB=setup("open",{"app.log":"start\n","vm.vhd":b"\0"*200000,"db.dat":b"a"*100000,"quiet.txt":"q","a.txt":"one","sub\\x.txt":"x"})
    os.link(S+"\\a.txt",S+"\\sub\\hard.txt")
    add(DB); cli("backup",DB,"--plugged","--scan"); cli("need",DB)
    log=open(S+"\\app.log","ab",buffering=0); log.write(b"more\n")
    vm=open(S+"\\vm.vhd","r+b",buffering=0); vm.seek(5000); vm.write(b"changed in place")
    f=open(S+"\\db.dat","r+b"); m=mmap.mmap(f.fileno(),0); m[100:110]=b"0123456789"
    open(S+"\\a.txt","a").write(" and two")
    time.sleep(1)
    for e in os.scandir(S): print("  listing",e.name,e.stat().st_size,"own",os.stat(e.path).st_size)
    cli("scan",DB); cli("need",DB)
    log.write(b"again\n")
    cli("scan",DB,"--bitrot"); cli("need",DB); cli("versions",DB,"src","db.dat"); cli("versions",DB,"src","sub/hard.txt")
    cli("backup",DB,"--plugged","--scan"); held(D["r"].root,S)
    m.close(); f.close(); vm.close(); log.close()
    cli("scan",DB,"--bitrot")
def locked():
    S,DB=setup("lock",{"locked.pst":b"mail"*50000,"other.txt":"o"})
    add(DB); cli("backup",DB,"--plugged","--scan")
    f=open(S+"\\locked.pst","r+b",buffering=0); f.write(b"NEW MAIL"); f.seek(100000); msvcrt.locking(f.fileno(),msvcrt.LK_NBLCK,5000); f.seek(0)
    cli("scan",DB); cli("scan",DB,"--bitrot"); cli("backup",DB,"--plugged","--scan"); cli("need",DB)
    cli("backup",DB,"--plugged","--scan","--shadow-copy"); cli("need",DB); held(D["r"].root,"C:\\work\\lock\\src")
    f.close()
def mounts():
    v=Drive("Photos2",mb=1500); L=v.letters[0]
    for i in range(30): w(f"{L}:\\old\\p{i:02d}.jpg",f"photo {i} "*200)
    S,DB=setup("mnt",{"a.txt":"a","b\\c.txt":"c"})
    os.makedirs(S+"\\Archive"); os.makedirs(S+"\\self"); w("C:\\work\\target\\t.txt","t")
    print(ps(f"mountvol {S}\\Archive (mountvol {L}: /L).Trim(); mountvol {L}: /D; mountvol {S}\\self (mountvol C: /L).Trim(); cmd /c mklink /J {S}\\junc C:\\work\\target; cmd /c dir {S}"))
    add(DB); cli("backup",DB,"--plugged","--scan"); cli("need",DB); cli("tree",DB); held(D["r"].root,S+"\\Archive")
    cli("scan",DB)
    print("--- the mounted folder as a root of its own, and as a drive")
    cli("new","C:\\work\\mnt\\two.brodalf",S+"\\Archive"); cli("scan","C:\\work\\mnt\\two.brodalf")
    d=Drive("Mounted",mb=1500); os.makedirs("C:\\mnt"); print(ps(f"mountvol C:\\mnt (mountvol {d.letters[0]}: /L).Trim(); mountvol {d.letters[0]}: /D"))
    cli("drive",DB,"C:\\mnt","Mounted disk","--new",inp="y\n"); cli("backup",DB,"C:\\mnt"); cli("status",DB); cli("drives",DB)
    print("--- unplugged"); diskpart([f'select vdisk file="{d.vhd}"',"detach vdisk"]); diskpart([f'select vdisk file="{v.vhd}"',"detach vdisk"]); time.sleep(2)
    print(ps(f"cmd /c dir C:\\ /a | findstr mnt")); cli("scan",DB); cli("need",DB); cli("status",DB); cli("backup",DB,"C:\\mnt"); cli("scan","C:\\work\\mnt\\two.brodalf")
    diskpart([f'select vdisk file="{v.vhd}"',"attach vdisk"]); time.sleep(3); cli("scan",DB); cli("scan","C:\\work\\mnt\\two.brodalf")
def names():
    S,DB=setup("nm",{"odd\\lone \ud83d x.txt":"half 1","odd\\lone \ud83e x.txt":"half 2","odd\\dir \udc00\\in.txt":"in","odd\\emoji \U0001F600.txt":"whole","odd\\n.txt":"n"})
    f=Drive("Fatty",fs="fat32",mb=1500); add(DB); cli("drive",DB,f.root,"Fatty","--new",inp="y\n")
    cli("backup",DB,"--plugged","--scan"); cli("need",DB); cli("tree",DB); cli("tree",DB,"--json")
    for r in (D["r"].root,D["b"].root,f.root): held(r,S)
    cli("check",DB,"Fatty"); cli("versions",DB,"src","odd/lone \\uD83D x.txt")
    cli("scan",DB)
    for r in (D["r"].root,D["b"].root,f.root): o="C:\\work\\nm\\o"+r[0]; cli("restore",DB,o,"--drive",r); cmp(S,o)
    a=App(DB); a.shot("names"); a.close(); f.delete()
def rot():
    x=Drive("Card",fs="exfat",mb=1000); S=x.root+"src"
    S,DB=setup("rot",{"Photos\\p1.jpg":b"1"*50000,"Photos\\p2.jpg":b"2"*50000},src=S)
    add(DB); cli("backup",DB,"--plugged","--scan"); time.sleep(5); cli("scan",DB)
    p=S+"\\Photos\\p2.jpg"; st=os.stat(p); b=bytearray(open(p,"rb").read()); b[999]=0; open(p,"wb").write(b); os.utime(p,ns=(st.st_mtime_ns,st.st_mtime_ns))
    cli("scan",DB); cli("scan",DB,"--bitrot"); cli("scan",DB)
    os.rename(p,x.root+"aside.jpg"); cli("restore",DB,S,"--path","Photos/p2.jpg"); cli("scan",DB); cli("status",DB)
    x.delete()
def kinds():
    S,DB=setup("kind",{"Garden":"v1","keep.txt":"k"})
    add(DB); cli("backup",DB,"--plugged","--scan"); time.sleep(1); w(S+"\\Garden","version 2"); cli("backup",DB,"--plugged","--scan"); T=time.strftime("%Y-%m-%d %H:%M:%S"); time.sleep(1.5)
    os.rename(S+"\\Garden",S+"\\x"); os.makedirs(S+"\\garden"); os.rename(S+"\\x",S+"\\garden\\Garden"); w(S+"\\garden\\photo1.jpg","p"); w(S+"\\garden\\deep\\budget.xlsx","b")
    cli("backup",DB,"--plugged","--scan"); cli("tree",DB); held(D["r"].root,S); cli("need",DB)
    cli("restore",DB,"C:\\work\\kind\\now"); cmp(S,"C:\\work\\kind\\now"); cli("restore",DB,"C:\\work\\kind\\then","--before",T); print(tree("C:\\work\\kind\\then"))
    a=App(DB); a.shot("kinds"); a.close()
def speed():
    top="C:\\t50"
    for d in range(500):
        os.makedirs(f"{top}\\d{d:04d}")
        for i in range(100):
            with open(f"{top}\\d{d:04d}\\file{i:03d}.txt","wb") as f: f.write(b"file %d %d\n"%(d,i))
    for where in (top,"\\\\localhost\\c$\\t50"):
        for n,exe in (("before",BASE),("after",MINE),("built here",CLI)):
            db=f"C:\\work\\sp-{n[0]}-{len(where)}.brodalf"; run(exe,"new",db,where); r=[run(exe,"scan",db) for _ in range(6)]
            print(where,n,"first %.2f s, rescans"%r[0][0]," ".join("%.2f"%x[0] for x in r[1:]),r[-1][2][-1:])
def merge():
    S="C:\\mv\\s"
    for i in range(6000):
        os.makedirs(f"{S}\\a\\f{i:05d}"); open(f"{S}\\a\\f{i:05d}\\m{i:05d}","wb").write(b"same")
    for n,exe in (("after",MINE),("before",BASE)):
        db=f"C:\\work\\mv-{n}.brodalf"; run(exe,"new",db,S); src,dst=("a","b") if n=="after" else ("b","c")
        t0=run(exe,"scan",db); os.rename(f"{S}\\{src}",f"{S}\\{dst}"); t=run(exe,"scan",db); print(n,"first %.1f rename %.1f"%(t0[0],t[0]),t[1],t[2][-1:])
step("drives",drives)
import sys as _s

def ctest():
    e=dict(os.environ,CI="1",BRODALF_TEST_EXFAT=D["b"].root)
    r=subprocess.run([str(HERE/"test_r1_e1.exe")],capture_output=True,text=True,env=e); print(r.stdout,r.stderr,r.returncode)
def bench():
    os.makedirs("C:\\bn")
    for i in range(10000): open("C:\\bn\\file%05d.txt"%i,"wb").write(b"x")
    r=subprocess.run([str(HERE/"bench2.exe"),"\\\\localhost\\c$\\bn","10000"],capture_output=True,text=True); print(r.stdout,r.stderr)
def share():
    os.makedirs("C:\\work",exist_ok=True); os.makedirs("C:\\shr"); print(ps("New-SmbShare -Name shr -Path C:\\shr -FullAccess Everyone | Out-String"))
    f=open("C:\\shr\\open.log","wb",buffering=0); f.write(b"1"); db="C:\\work\\share.brodalf"
    cli("new",db,"\\\\localhost\\shr"); cli("scan",db); f.write(b"2345"); time.sleep(12); cli("scan",db); cli("tree",db); f.close()
def window():
    S,DB=setup("win",{"doc":"v1","keep.txt":"k"})
    v=Drive("Disk3",mb=1000); L=v.letters[0]; w(f"{L}:\\pics\\one.jpg","1"*3000); os.makedirs(S+"\\Archive")
    print(ps(f"mountvol {S}\\Archive (mountvol {L}: /L).Trim(); mountvol {L}: /D"))
    add(DB); cli("backup",DB,"--plugged","--scan")
    diskpart([f'select vdisk file="{v.vhd}"',"detach vdisk"]); time.sleep(2)
    a=App(DB); time.sleep(12); a.shot("window-unplugged"); a.close(); cli("tree",DB)
def shspeed():
    top="C:\\t50"
    for d in range(500):
        os.makedirs(f"{top}\\d{d:04d}")
        for i in range(100): open(f"{top}\\d{d:04d}\\file{i:03d}.txt","wb").write(b"file %d %d\n"%(d,i))
    for where in (top,"\\\\localhost\\c$\\t50"):
        for n,exe in (("before",BASE),("after",CLI)):
            db=f"C:\\work\\sp-{n[0]}-{len(where)}.brodalf"; run(exe,"new",db,where); r=[run(exe,"scan",db) for _ in range(6)]
            print(where,n,"first %.2f s, rescans"%r[0][0]," ".join("%.2f"%x[0] for x in r[1:]),r[-1][2][-1:])
for f in (bench,share,shspeed,window): step(f.__name__,f)
