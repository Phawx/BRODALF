from lab import *
import hashlib, mmap, random, shutil, traceback
W=Path("C:/w"); W.mkdir(exist_ok=True)
LP="\\\\?\\"
def sha(p):
    with open(LP+str(p),"rb") as f: return hashlib.sha256(f.read()).hexdigest()
def step(f):
    print(f"\n######## {f.__name__}", flush=True)
    try: f()
    except Exception: traceback.print_exc()
    sys.stdout.flush()
def inplace(p, off, data):
    st=os.stat(p)
    with open(p,"r+b") as f: f.seek(off); f.write(data)
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
def mm(p, off, data):
    with open(p,"r+b") as f:
        m=mmap.mmap(f.fileno(),0); m[off:off+len(data)]=data; m.flush(); m.close()
def compare(root, d, rel):
    got={sha(x) for x in Path(d.root).rglob("*") if x.is_file()}
    for r in rel: print(f"   {r}: PC's contents are on the drive: {sha(root/r) in got}")

def exfat_source():
    src=Drive("Lexar","exfat",300); blue=Drive("Blue","ntfs",1200)
    root=Path(src.root)/"Stuff"; root.mkdir()
    for n,sz in [("My Volume",3_000_000),("song.mp3",300_000),("photo.jpg",200_000),("mapped.dat",200_000),("other.txt",50)]:
        (root/n).write_bytes(os.urandom(sz))
    for f in root.iterdir(): os.utime(f,(1.7e9,1.7e9))
    time.sleep(3)
    db=W/"ex.brodalf"
    cli("new",db,root); cli("scan",db); cli("drive",db,blue.root,"Blue"); cli("target",db,1); cli("backup",db,blue.root)
    print("== a VeraCrypt volume without an extension, an mp3 tag, a jpg's tag edited in place, date kept; mapped.dat through a memory map")
    inplace(root/"My Volume",1000,os.urandom(500000)); inplace(root/"song.mp3",50,b"New Artist"); inplace(root/"photo.jpg",50,b"New tag")
    mm(root/"mapped.dat",50,b"written through a memory map")
    src.unplug(); src.plug(); time.sleep(3)
    cli("scan",db); cli("backup",db,blue.root,"--scan"); cli("need",db); cli("status",db); cli("roots",db)
    compare(root,blue,[f.name for f in root.iterdir()])
    a=App(db,wait=12); a.shot("exfat-verdict"); a.close()
    print("== control: the same on NTFS (C:)")
    r2=W/"nt"; shutil.copytree(root,r2); db2=W/"nt.brodalf"
    cli("new",db2,r2); cli("scan",db2,quiet=True); cli("drive",db2,blue.root,"Blue",quiet=True); cli("backup",db2,blue.root,quiet=True)
    inplace(r2/"My Volume",1000,os.urandom(500000)); inplace(r2/"song.mp3",50,b"Newer Artst"); mm(r2/"mapped.dat",50,b"WRITTEN through a memory map")
    time.sleep(3); cli("backup",db2,blue.root,"--scan"); compare(r2,blue,[f.name for f in r2.iterdir()])
    src.delete(); blue.delete()

def moved_root():
    src=Drive("Photos1","ntfs",300); man=Drive("Manual","ntfs",300); blue=Drive("Blue2","ntfs",1200)
    root=Path(src.root)/"Photos"; root.mkdir()
    for i in range(100): (root/f"p{i}.jpg").write_bytes(os.urandom(3000+i))
    db=W/"mv.brodalf"; cli("new",db,root); cli("scan",db); cli("drive",db,blue.root,"Blue"); cli("target",db,1); cli("backup",db,blue.root,quiet=True)
    shutil.copytree(root,Path(man.root)/"Photos")
    src.unplug(); a=App(db,wait=14); a.shot("moved-1-away"); a.close()
    # comes back under another letter
    old=src.letters[0]; new=_letters_free()
    diskpart([f'select vdisk file="{src.vhd}"',"attach vdisk"]); time.sleep(3)
    ps(f"Get-Partition -DriveLetter {old} | Set-Partition -NewDriveLetter {new}"); src.letters=[new]; time.sleep(2)
    root=Path(src.root)/"Photos"; print("real folder is at",root,root.exists())
    (root/"new.jpg").write_bytes(b"new picture"); (root/"p1.jpg").write_bytes(b"edited")
    cli("scan",db); cli("backup",db,blue.root); cli("need",db); cli("roots",db)
    a=App(db,wait=14); a.shot("moved-2-back-other-letter"); print([d.window_text() for d in a.dialogs()]); a.close()
    ps(f"Get-Partition -DriveLetter {new} | Set-Partition -NewDriveLetter {old}"); src.letters=[old]; time.sleep(2)
    cli("scan",db); cli("need",db)
    a=App(db,wait=14); a.shot("moved-3-back-same-letter"); print([d.window_text() for d in a.dialogs()]); a.close()
    src.delete(); man.delete(); blue.delete()
def _letters_free():
    from lab import _letters
    return _letters(1)[0]

def fuzz(seed, secs, box):
    R=random.Random(seed); T=W/f"fz{seed}"; pc=T/"pc"; (pc/"A").mkdir(parents=True); (pc/"B").mkdir()
    db=T/"m.brodalf"; log=[]
    def run(*a):
        rc,o=cli(*a,quiet=True); log.append(f"$ {' '.join(map(str,a))}\n{o}[exit {rc}]"); return rc,o
    def files(d):
        r=[]
        for a,_,fs in os.walk(LP+str(d)): r+= [os.path.join(a,f) for f in fs]
        return r
    def tree(d): return {f[len(LP+str(d))+1:]:hashlib.sha256(open(f,"rb").read()).hexdigest() for f in files(d)}
    names=["a.txt","A.TXT","b.v2.txt","b.txt","\u00e9.jpg","e\u0301.jpg","x.brodalf-tmp","plan","plan.v2","l"+"o"*240+".doc","dot.","space ","aux.c","NUL","\U0001f600.png","\ud83d.txt","z.bdenc","ß.txt","SS.txt","İ.txt","i̇.txt"]
    dirs=["","sub\\","sub\\deep\\",".versions\\","BRODALF\\","D"*120+"\\"+"E"*120+"\\","trail.\\"]
    def anyn(): return LP+str(pc)+"\\"+R.choice("AB")+"\\"+R.choice(dirs)+R.choice(names+[f"f{R.randrange(20)}.dat"])
    def content(): return R.choice([b"",b"same %d"%R.randrange(3),os.urandom(100),os.urandom(100),os.urandom(5000),os.urandom(70000)])
    def op():
        fs=files(pc); k=R.random()
        try:
            if k<.35 or not fs:
                p=anyn(); os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"wb").write(content()); log.append("put "+p); return
            f=R.choice(fs); g=R.choice(fs); st=os.stat(f)
            if k<.5: open(f,"r+b").write(os.urandom(st.st_size)); os.utime(f,ns=(st.st_atime_ns,st.st_mtime_ns)); log.append("edit, size and date kept "+f)
            elif k<.55 and st.st_size: mm(f,0,os.urandom(min(50,st.st_size))); log.append("mmap "+f)
            elif k<.62: open(f,"ab").write(b"x"); log.append("append "+f)
            elif k<.72: p=anyn(); os.makedirs(os.path.dirname(p),exist_ok=True); os.rename(f,p); log.append(f"mv {f} {p}")
            elif k<.76: p=os.path.join(os.path.dirname(f),os.path.basename(f).swapcase()); os.rename(f,p); log.append(f"recase {f} {p}")
            elif k<.82 and f!=g: os.rename(f,LP+str(T)+"\\x"); os.rename(g,f); os.rename(LP+str(T)+"\\x",g); log.append(f"swap {f} {g}")
            elif k<.89: os.remove(f); log.append("rm "+f)
            elif k<.94 and f!=g: shutil.copy2(f,g); log.append(f"cp {f} {g}")
            else: os.chmod(f,0o444 if R.random()<.5 else 0o666); log.append("readonly toggle "+f)
        except OSError as e: log.append(f"({e})")
    for _ in range(12): op()
    run("new",db,pc/"A",pc/"B"); run("scan",db); tag=f"-{seed}"
    for i,d in enumerate(box): run("drive",db,d.root,f"D{i}")
    end=time.time()+secs; n=0; bad=0
    while time.time()<end:
        n+=1
        for _ in range(R.randrange(1,8)): op()
        d=R.choice(box); run("scan",db); run("backup",db,d.root,"--accept-changes")
        if n%4==0:
            run("scan",db); d=R.choice(box); rb,_=run("backup",db,d.root,"--accept-changes"); out=T/f"out{n}"; rc,o=run("restore",db,out,"--drive",d.root)
            a=tree(pc); b=tree(out) if out.exists() else {}
            diff=[r for r in a if b.get(r)!=a[r]]; extra=[r for r in b if r not in a]
            if diff or extra:
                print(f"seed {seed} round {n} drive {d.label}: backup exit {rb}, restore exit {rc}; not as on the PC: {[x.encode('ascii','backslashreplace') for x in diff]} extra {[x.encode('ascii','backslashreplace') for x in extra]}")
                if rc==0: bad+=1; print("!!! restore said all is well"); print(o.encode('ascii','backslashreplace').decode())
                elif bad<3: bad+=1; print(o.encode('ascii','backslashreplace').decode()[-1500:])
            subprocess.run(["cmd","/c","rd","/s","/q",LP+str(out)])
    (OUT/f"fuzz-{seed}.txt").write_text("\n".join(log),encoding="utf-8",errors="backslashreplace")
    print(f"seed {seed}: {n} rounds, {bad} bad")
def fuzz_all():
    box=[Drive("NT","ntfs",1200),Drive("EX","exfat",1200),Drive("F32","fat32",1200)]
    for s in (1,2,3): fuzz(s,100,box)

step(exfat_source); step(moved_root); step(fuzz_all)
