from lab import *
import random,hashlib,json,traceback,shutil,collections
W=Path("C:/work"); W.mkdir(exist_ok=True); SRC=W/"src"; DB=W/"my.brodalf"; R=random.Random(77)
def step(name):
    def d(f):
        print("\n=================",name)
        try: f()
        except Exception: traceback.print_exc(file=sys.stdout)
        sys.stdout.flush()
    return d
def L(p): return "\\\\?\\"+os.path.abspath(p)
def w(rel,b):
    p=SRC/rel; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b)
def hashes(d):
    r=collections.defaultdict(list)
    for dp,_,fs in os.walk(L(d)):
        for f in fs:
            p=os.path.join(dp,f); r[hashlib.sha256(open(p,"rb").read()).hexdigest()].append(os.path.relpath(p,L(d)).replace("\\","/"))
    return r
def J(*a):
    r=subprocess.run([CLI,a[0],str(DB),*a[1:],"--json"],stdin=subprocess.DEVNULL,capture_output=True)
    try: return json.loads(r.stdout.decode("utf-8")),r.returncode
    except Exception: print("BAD JSON",a,r.stdout[:300],r.stderr[:300]); return {},r.returncode
D={"Red":Drive("Red",mb=1300),"Exf":Drive("Exf",fs="exfat",mb=700),"Fat":Drive("Fat",fs="fat32",mb=560),"Ref":Drive("Two",mb=1500)}
plugged=set(D); lost=set()
def blob(): return R.randbytes(R.choice([0,1,3000,50000,300000])) + R.randbytes(9)
def files(): return sorted(os.path.relpath(os.path.join(d,f),SRC).replace("\\","/") for d,_,fs in os.walk(SRC) for f in fs)
def compare(tag):
    dh={}
    for n,d in D.items():
        if n not in plugged: d.plug()
        dh[n]={h for h,ps in hashes(d.root+"BRODALF").items() if any(".damaged" not in p for p in ps)}
        if n not in plugged: d.unplug()
    sh={p:h for h,ps in hashes(SRC).items() for p in ps}; T=J("target")[0]["copies"]
    cop={p:sum(h in dh[n] for n in D if n not in lost) for p,h in sh.items()}
    j,_=J("at-risk","--all"); jr={f["root"]+"/"+f["path"]:f["copies"] for f in j["files"]}; tr={p:k for p,k in cop.items() if k<T}
    if jr!=tr: print("DIFF",tag,"at-risk app-only",{k:v for k,v in jr.items() if tr.get(k)!=v},"truth",{k:v for k,v in tr.items() if jr.get(k)!=v})
    nj,rc=J("need")
    if nj["files_at_risk"]!=len(tr) or nj["files_total"]!=len(sh): print("DIFF",tag,"need",nj["files_at_risk"],len(tr),nj["files_total"],len(sh))
    st={x["drive"]:x for x in J("status")[0]}
    for n in D:
        if n in lost: continue
        k=sum(h in dh[n] for h in sh.values())
        if st[n]["files_current"]!=k: print("DIFF",tag,"status",n,st[n]["files_current"],k)
    print(tag,"files",len(sh),"at risk",len(tr),"of target",T); return sh
@step("fuzz on NTFS, exFAT, FAT32")
def _():
    for r in ("Home","Pics"):
        for d in ("Docs","a b/ü","deep/x/y"):
            for i in range(7): w(f"{r}/{d}/f{i}.dat",blob())
    q=dict(quiet=True); cli("new",DB,SRC/"Home",SRC/"Pics",**q); cli("option",DB,"reserve_mb","400MB",**q); cli("scan",DB,**q)
    for n,d in D.items(): cli("drive",DB,d.root,n,**q)
    t0=time.time()
    for s in range(22):
        if time.time()-t0>420: break
        ops=[]
        for _i in range(R.randint(1,5)):
            fs=files(); f=R.choice(fs); op=R.choice("mod new del ren rendir case unplug plug touch lostfound target move".split())
            try:
                if op=="mod": w(f,blob())
                elif op=="new": w(R.choice(["Home/Docs","Pics/new","Home/Ünï","Pics/ends."[:9]])+f"/n{s}_{_i}.dat",blob())
                elif op=="del": os.remove(SRC/f)
                elif op=="ren": os.rename(SRC/f,SRC/(os.path.dirname(f)+f"/r{s}{_i}_{os.path.basename(f)[-12:]}"))
                elif op=="move": (SRC/"Pics/moved").mkdir(exist_ok=True); os.rename(SRC/f,SRC/f"Pics/moved/m{s}{_i}.dat")
                elif op=="case": os.rename(SRC/f,SRC/os.path.dirname(f)/os.path.basename(f).swapcase())
                elif op=="rendir": ds=[os.path.join(d,x) for d,xs,_ in os.walk(SRC) for x in xs if Path(d)!=SRC]; d=R.choice(ds); os.rename(d,d+"_"); f=d
                elif op=="touch": os.utime(SRC/f)
                elif op=="unplug" and len(plugged)>1: f=R.choice(sorted(plugged)); D[f].unplug(); plugged.discard(f)
                elif op=="plug" and len(plugged)<4: f=R.choice(sorted(set(D)-plugged)); D[f].plug(); plugged.add(f)
                elif op=="lostfound" and R.random()<.4:
                    if lost: f=lost.pop(); cli("drive-found",DB,f,quiet=True)
                    else: f=R.choice(sorted(D)); cli("drive-lost",DB,f,"lost","--yes",quiet=True); lost.add(f)
                elif op=="target": f=str(R.randint(1,3)); cli("target",DB,f,quiet=True)
                else: continue
                ops.append((op,f))
            except OSError as e: pass
        print(s,ops); rc,o=cli("scan",DB,quiet=True)
        if rc: print("scan",rc,o)
        compare(f"{s}a"); a=["--plugged"] if R.random()<.5 else [R.choice(sorted(plugged-lost) or ["--plugged"])]
        rc,o=cli("backup",DB,*a,"--accept-changes",quiet=True); print("  backup",a,rc,o.split("the full copies")[0][-300:] if rc else ""); compare(f"{s}b")
    for n in sorted(set(D)-plugged): D[n].plug(); plugged.add(n)
    for n in list(lost): cli("drive-found",DB,n,quiet=True); lost.discard(n)
    cli("backup",DB,"--plugged"); sh=compare("end"); rc,o=cli("restore",DB,W/"out"); got={p:h for h,ps in hashes(W/"out").items() for p in ps}
    print("RESTORE diff",[p for p in sh if got.get(p)!=sh[p]][:8],"extra",[p for p in got if p not in sh][:8])
    for n in D: rc,o=cli("check",DB,n)
@step("letters swapped / changed")
def _():
    a,b=D["Red"],D["Ref"]; la,lb=a.letters[0],b.letters[0]
    print(ps(f"Set-Partition -DriveLetter {la} -NewDriveLetter G; Set-Partition -DriveLetter {lb} -NewDriveLetter {la}; Set-Partition -DriveLetter G -NewDriveLetter {lb}")); w("Home/after swap.txt",b"swap"*50)
    cli("scan",DB); cli("need",DB); cli("status",DB,"Red"); cli("backup",DB,"Red"); cli("backup",DB,la+":\\"); cli("backup",DB,"--plugged"); cli("need",DB); cli("status",DB)
    a.letters,b.letters=[lb],[la]; compare("swap")
    print(ps(f"Set-Partition -DriveLetter {lb} -NewDriveLetter G")); a.letters=["G"]; w("Home/after move.txt",b"mv"*50); cli("scan",DB); cli("backup",DB,"Red"); cli("need",DB)
@step("quoting in cmd, names with other case")
def _():
    env=dict(os.environ,PATH=os.path.dirname(CLI)+";"+os.environ["PATH"])
    for l in ['brodalf-cli need "C:\\work\\my.brodalf"','brodalf-cli drive C:\\work\\my.brodalf "G:\\" "Blue WD"','brodalf-cli backup C:\\work\\my.brodalf G:','brodalf-cli backup C:\\work\\my.brodalf g:\\','brodalf-cli backup C:\\work\\my.brodalf red','brodalf-cli versions C:\\work\\my.brodalf "home/AFTER swap.txt"','brodalf-cli versions C:\\work\\my.brodalf "C:\\work\\src\\Home\\after swap.txt"','brodalf-cli star C:\\work\\my.brodalf "Home\\after swap.txt"','brodalf-cli at-risk C:\\work\\my.brodalf | findstr goal','brodalf-cli search C:\\work\\my.brodalf ünï']:
        r=subprocess.run("cmd /s /c \"chcp 65001 >nul & "+l+"\"",stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=env); print(f"cmd> {l}\n{r.stdout.decode('utf-8','replace').rstrip()}\n[exit {r.returncode}]\n")
@step("window open at the same time; junction, hard link, subst")
def _():
    a=App(DB,wait=6); cli("need",DB); cli("backup",DB,"Red"); cli("scan",DB); a.close()
    print(subprocess.run(f'mklink /J "{SRC}\\Home\\jn" "{SRC}\\Pics" & mklink /H "{SRC}\\Home\\hard.txt" "{SRC}\\Home\\after swap.txt" & subst M: "{SRC}\\Pics"',shell=True,capture_output=True,text=True).stdout)
    cli("scan",DB); cli("need",DB); cli("add",DB,"M:\\"); cli("backup",DB,"--plugged"); cli("need",DB)
