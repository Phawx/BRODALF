import os,time,traceback,hashlib,random,shutil,subprocess
from lab import *
r=random.Random(3); W=r"C:\s3"; P=W+r"\pc"; os.makedirs(P+r"\Dok\sub"); os.makedirs(P+r"\Foto"); db=W+r"\f.brodalf"
X="\\\\?\\"
def w(p,b): 
    os.makedirs(X+os.path.dirname(P+"\\"+p),exist_ok=True)
    with open(X+P+"\\"+p,"wb") as f: f.write(b if isinstance(b,bytes) else r.randbytes(b))
def h(p):
    s=hashlib.sha256()
    with open(p,"rb") as f:
        while b:=f.read(1<<20): s.update(b)
    return s.hexdigest()
def tree(b): 
    b=X+b; return {os.path.relpath(os.path.join(d,f),b):(h(os.path.join(d,f)),round(os.stat(os.path.join(d,f)).st_mtime)) for d,_,fs in os.walk(b) for f in fs}
def cmp(n,rc,out,want):
    g=tree(out) if os.path.exists(out) else {}; print("##CMP",n,"rc",rc,"want",len(want),"got",len(g),"wrong",[k for k in want if k in g and g[k][0]!=want[k][0]][:5],"missing",[k for k in want if k not in g][:8],"time",[(k,g[k][1]-want[k][1]) for k in want if k in g and abs(g[k][1]-want[k][1])>2][:5],"extra",[k for k in g if k not in want][:5])
def step(f):
    print("\n########",f.__name__)
    try: f()
    except Exception: traceback.print_exc()
D={}
def setup():
    for i in range(30): w(rf"Dok\brief {i}.docx",4000+i); w(rf"Foto\IMG_{i:03}.jpg",90000+i)
    w("Dok\\"+"\\".join(["Sehr langer Ordnername mit vielen Zeichen %d"%i for i in range(9)])+r"\ende.txt",b"lang")
    w("Dok\\e\u0301te.txt",b"nfd"); w("Dok\\\u00e9te.txt",b"nfc"); w("Dok\\punkt.",b"dot"); w("Dok\\leer ",b"space"); w("Dok\\emoji \U0001F600.txt",b"em"); w(r"Dok\sub\leer.txt",b"")
    ps(rf"attrib +r +h '{P}\Dok\brief 3.docx'; Set-Content -Path '{P}\Dok\brief 4.docx' -Stream extra -Value hidden")
    D["N"]=Drive("Schrank","ntfs",1200); D["E"]=Drive("Buero","exfat",1200); D["F"]=Drive("Alt","fat32",7000)
    cli("new",db,P+r"\Dok",P+r"\Foto"); cli("scan",db)
    for k,n in(("N","Schrank"),("E","Buero"),("F","Alt")): cli("drive",db,D[k].root,n,quiet=True)
    cli("backup",db,"--plugged"); cli("at-risk",db)
    for k in D: rc,_=cli("restore",db,rf"C:\o_{k}","--drive",D[k].root); cmp(k,rc,rf"C:\o_{k}",tree(P))
    print(ps(r"attrib 'C:\o_N\Dok\brief 3.docx'"))
def locked():
    p=P+r"\Dok\brief 1.docx"; w(r"Dok\brief 1.docx",5555)
    q=subprocess.Popen(["powershell","-NoProfile","-Command",f"$f=[IO.File]::Open('{p}','Open','ReadWrite','None'); Start-Sleep 25"]); time.sleep(4)
    cli("backup",db,"--plugged","--scan"); cli("at-risk",db); cli("need",db); q.kill(); q.wait(); cli("backup",db,"--plugged","--scan"); cli("need",db)
def case():
    os.rename(P+r"\Foto\IMG_001.jpg",P+r"\Foto\img_001.JPG"); os.rename(P+r"\Foto",P+r"\foto2"); os.rename(P+r"\foto2",P+r"\FOTO"); cli("backup",db,"--plugged","--scan"); rc,_=cli("restore",db,r"C:\o_case"); cmp("case",rc,r"C:\o_case",{k.replace("FOTO","Foto"):v for k,v in tree(P).items()})
def letters():
    a,b=D["N"].letters[0],D["E"].letters[0]
    print(ps(f"Set-Partition -DriveLetter {a} -NewDriveLetter G; Set-Partition -DriveLetter {b} -NewDriveLetter {a}; Set-Partition -DriveLetter G -NewDriveLetter {b}"))
    D["N"].letters,D["E"].letters=[b],[a]; w(r"Dok\nach Tausch.txt",b"x1"); cli("backup",db,"Schrank","--scan"); cli("status",db); cli("backup",db,D["N"].root); cli("backup",db,"--plugged"); cli("need",db)
def big():
    p=P+r"\Foto\film.mkv"; 
    with open(p,"wb") as f:
        f.write(r.randbytes(1000)); f.seek(4400*1024*1024-10); f.write(b"end of film")
    cli("scan",db); cli("preview",db,D["F"].root); cli("backup",db,D["F"].root); cli("need",db); cli("at-risk",db); os.remove(p); cli("scan",db)
def restore_place():
    now=tree(P+r"\Dok"); w(r"Dok\brief 5.docx",b"my newer edit not backed up"); os.remove(P+r"\Dok\brief 6.docx"); w(r"Dok\nie gesichert.txt",b"n")
    cli("restore",db,P+r"\Dok","--root","Dok"); print(open(P+r"\Dok\brief 5.docx","rb").read(40),os.path.exists(P+r"\Dok\brief 6.docx")); cli("restore",db,P+r"\Dok","--root","Dok","--keep-both"); print(open(P+r"\Dok\brief 5.docx","rb").read(40),[f for f in os.listdir(P+r"\Dok") if "restored" in f])
    cli("need",db); cli("backup",db,"--plugged","--scan"); cli("need",db)
def readonly():
    v=D["N"].vhd; D["N"].unplug(); print(ps(f"Mount-DiskImage -ImagePath '{v}' -Access ReadOnly")); time.sleep(3); w(r"Dok\ro.txt",b"ro"); cli("scan",db,quiet=True); cli("backup",db,"--plugged"); cli("need",db); cli("status",db,"Schrank"); rc,_=cli("restore",db,r"C:\o_ro","--drive",D["N"].root); print(ps(f"Dismount-DiskImage -ImagePath '{v}'")[:100]); time.sleep(2); D["N"].plug(); cli("backup",db,"Schrank"); cli("need",db)
def newpc():
    now=tree(P); 
    for f in os.listdir(W):
        if f.startswith("f.brodalf"): os.remove(W+"\\"+f)
    os.rename(P,W+r"\oldpc"); D["N"].unplug(); D["F"].unplug(); nd=W+r"\n.brodalf"; cli("recover",D["E"].root,nd); cli("restore",nd,P+r"\Dok","--root","Dok"); cli("restore",nd,P+r"\Foto","--root","Foto"); cmp("newpc",0,P,{k.replace("FOTO","Foto"):v for k,v in now.items()}); cli("scan",nd); cli("need",nd); D["N"].plug(); D["F"].plug(); cli("backup",nd,"--plugged"); cli("need",nd); cli("check",nd,"Buero"); cli("check",nd,"Schrank"); cli("check",nd,"Alt")
for f in (setup,locked,case,letters,big,restore_place,readonly,newpc): step(f)
