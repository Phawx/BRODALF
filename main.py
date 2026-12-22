import sys, threading
from lab import *
log=open(OUT/"log.txt","w",buffering=1,encoding="utf-8"); sys.stdout=log
from util import *
W="C:\\work"
def attrs():
    s=W+"\\at"
    w(s+"\\plain.txt","p"); w(s+"\\hid.txt","h"); w(s+"\\sys.ini","s"); w(s+"\\ro.txt","r"); w(s+"\\F\\desktop.ini","d"); w(s+"\\H\\x.txt","x")
    for a,p in (("+h","hid.txt"),("+h +s","sys.ini"),("+r","ro.txt"),("+h +s","F\\desktop.ini"),("+r","F"),("+h","H")): subprocess.run(f'attrib {a} "{s}\\{p}"',shell=True)
    for fs in ("ntfs","fat32","exfat"):
        db=f"{W}\\at-{fs}.brodalf"; d=Drive("AT"+fs,fs=fs,mb=1500); cli("new",db,s); cli("option",db,"reserve_mb","0"); cli("drive",db,d.root,"AT"); cli("backup",db,"AT","--scan"); out=f"{W}\\at-out-{fs}"; cli("restore",db,out)
        def al(p): return {l[21:].strip().replace(p,""):l[:20].replace(" ","") for l in subprocess.run(f'attrib "{p}\\*" /s /d',shell=True,capture_output=True,text=True).stdout.splitlines()}
        a,b=al(s),al(out); print("### attrs",fs,"same" if a==b else ("DIFFER",a,b)); print("copies on the drive:",al(d.root+"BRODALF")); d.delete()
step("attrs",attrs)
def case():
    s=W+"\\case"; os.makedirs(s+"\\Case"); print(subprocess.run(f'fsutil file setCaseSensitiveInfo "{s}\\Case" enable',shell=True,capture_output=True,text=True))
    for i,n in enumerate(("Makefile","makefile","MAKEFILE","mAkefile","a.h","A.h","\u00c9t\u00e9.txt","\u00e9t\u00e9.txt")): w(s+"\\Case\\"+n,f"contents {i}")
    db=W+"\\case.brodalf"; cli("new",db,s); cli("option",db,"reserve_mb","0")
    for fs in ("ntfs","exfat"):
        d=Drive("C"+fs,fs=fs,mb=1500); cli("drive",db,d.root,"C"+fs); cli("backup",db,"C"+fs,"--scan"); cli("backup",db,"C"+fs); cli("check",db,"C"+fs)
        w(s+"\\Case\\makefile","changed "+fs); cli("backup",db,"C"+fs,"--scan"); cli("versions",db,"case","Case/makefile")
        out=f"{W}\\case-out-{fs}"; os.makedirs(out+"\\Case"); subprocess.run(f'fsutil file setCaseSensitiveInfo "{out}\\Case" enable',shell=True); cli("restore",db,out); print("### case",fs,cmp(s,out))
step("case",case)
def dest():
    s=W+"\\ds"
    for i in range(3000): w(f"{s}\\d{i//100}\\f{i}.bin",os.urandom(30000))
    db=W+"\\ds.brodalf"; b=Drive("Src",mb=1500); cli("new",db,s); cli("option",db,"reserve_mb","0"); cli("drive",db,b.root,"Src"); cli("backup",db,"Src","--scan",quiet=True)
    cli("restore",db,"Q:\\there"); cli("restore",db,"C:\\nope?bad"); cli("restore-plan",db,"--dest","Q:\\there")
    for fs in ("ntfs","exfat"):
        d=Drive("Dst"+fs,fs=fs,mb=1500); out=d.root+"back"
        p=subprocess.Popen([CLI,"restore",db,out],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        t=time.time()
        while time.time()-t<60:
            try: n=sum(len(f) for _,_,f in os.walk(out))
            except OSError: n=0
            if n>600: break
            time.sleep(.02)
        d.unplug(); o=p.communicate(timeout=300)[0].decode("utf-8","replace"); print(f"### dest pulled at {n} files, {fs}: exit {p.returncode}, {len(o.splitlines())} lines\n"+o[-3000:])
        d.plug(); print("left:",[f for _,_,x in os.walk(out) for f in x if f.endswith("-tmp")]); cli("restore",db,out); print("### left after:",[f for _,_,x in os.walk(out) for f in x if f.endswith("-tmp")], "differences", cmp(s,out)); d.delete()
step("dest",dest)
M=W+"\\Many"
def mk():
    for d in range(100):
        os.makedirs(f"{M}\\d{d:03}")
        for i in range(100):
            with open(f"{M}\\d{d:03}\\f{i:03}.txt","w") as f: f.write(f"{d} {i} text"*50)
step("10,000 files",mk)
def go():
    d2=W+"\\many.brodalf"; cli("new",d2,M); cli("scan",d2)
    for fs in ("ntfs","exfat","fat32"):
        v=Drive("M"+fs,fs=fs,mb=3000); cli("drive",d2,v.root,"M"+fs)
        t=time.time(); subprocess.run(["robocopy",M,v.root+"plain","/e","/njh","/njs","/nfl","/ndl"],capture_output=True); a=time.time()-t
        t=time.time(); ps(f"Write-VolumeCache {v.letters[0]}"); f=time.time()-t
        t=time.time(); cli("backup",d2,"M"+fs,timeout=1500); b=time.time()-t
        t=time.time(); cli("restore",d2,v.root+"r",timeout=1500); c=time.time()-t; print(f"### {fs}: robocopy {a:.1f}s + flush {f:.1f}s, brodalf {b:.1f}s, restore onto it {c:.1f}s"); v.delete()
step("times",go)
