from lab import *
import hashlib, mmap, random, shutil, traceback, winreg
W=Path("C:/w"); W.mkdir(exist_ok=True)
LP="\\\\?\\"
FAILS=[]
def ok(c,what):
    print(("ok   " if c else "FAIL ")+what, flush=True)
    if not c: FAILS.append(what)
def sha(p):
    with open(LP+str(p),"rb") as f: return hashlib.sha256(f.read()).hexdigest()
def step(f,*a):
    print(f"\n######## {f.__name__} {a}", flush=True)
    try: f(*a)
    except Exception: traceback.print_exc(); FAILS.append(f.__name__+" threw")
    sys.stdout.flush()
def inplace(p, off, data):
    st=os.stat(p)
    with open(p,"r+b") as f: f.seek(off); f.write(data)
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
def mm(p, off, data):
    with open(p,"r+b") as f:
        m=mmap.mmap(f.fileno(),0); m[off:off+len(data)]=data; m.flush(); m.close()
def lang(code):
    k=winreg.CreateKey(winreg.HKEY_CURRENT_USER,r"Software\BRODALF"); winreg.SetValueEx(k,"Language",0,winreg.REG_SZ,code)
def ui(a,name):
    a.shot(name)
    t=[c.window_text() for c in a.win.descendants() if c.is_visible() and c.window_text().strip()]
    r=[x for x in t if len(x)>12][:60]
    print("  window says:", r)
    for d in a.dialogs():
        x=[c.window_text() for c in d.descendants() if c.window_text().strip()][:16]
        try:
            u=a.uia(d); y=[e.window_text() for e in u.descendants() if e.window_text().strip()][:24]
        except Exception as e: y=[repr(e)]
        print("  dialog:", d.window_text(), x, y); r+=x+y
    return " | ".join(r)
def press(a,text):
    for d in a.dialogs():
        try: a.button(text,d); time.sleep(6); return True
        except RuntimeError: pass
        try:
            for e in a.uia(d).descendants(control_type="Button"):
                if e.window_text().startswith(text): e.invoke(); time.sleep(6); return True
        except Exception as x: print("  uia:",x)
    print("  no button",text); return False
def free():
    from lab import _letters
    return _letters(1)[0]
def letter(d,new):
    ps(f"Get-Partition -DriveLetter {d.letters[0]} | Set-Partition -NewDriveLetter {new}"); d.letters=[new]; time.sleep(2)
def back(d,label):
    """plugged in again under a new letter"""
    f=free(); diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(3)
    ps(f"Get-Volume -FileSystemLabel {label} | Get-Partition | Set-Partition -NewDriveLetter {f}"); d.letters=[f]; time.sleep(2)
def made(root,a,b):
    root.mkdir(parents=True,exist_ok=True)
    for i in range(a,b): (root/f"p{i}.jpg").write_bytes(os.urandom(3000+i))
def names(root): return {str(f.relative_to(root)):sha(f) for f in root.rglob("*") if f.is_file()}
def compare(d,root):
    got={sha(x) for x in Path(d.root).rglob("*") if "System Volume Information" not in str(x) and x.is_file()}
    return [str(f.relative_to(root)) for f in root.rglob("*") if f.is_file() and sha(f) not in got]

def letter_taken():
    real=Drive("Real1","ntfs",300); old=Drive("Old1","ntfs",300); blue=Drive("Blue1","ntfs",1200); L=real.letters[0]
    root=Path(real.root)/"Photos"; made(root/"2023",0,90); shutil.copytree(root,Path(old.root)/"Photos")
    made(root/"2024",90,100)
    for i in range(3): open(root/"2023"/f"p{i}.jpg","ab").write(b"edited later")
    db=W/"lt.brodalf"; cli("new",db,root,quiet=True); cli("scan",db); cli("drive",db,blue.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,blue.root,quiet=True)
    want=names(root)
    print("== the real disk is unplugged; the old one gets the letter",L)
    real.unplug(); letter(old,L); time.sleep(1); os.utime(Path(old.root)/"Photos")
    for code,n in (("en","1-en"),("de","1-de"),("es","1-es")):
        lang(code); a=App(db,wait=14); t=ui(a,"lt-"+n)
        if code=="en": ok("another disk" in t.lower(),"window says it is another disk")
        a.close()
    lang("en")
    e,o=cli("scan",db); ok(e==2 and "another disk" in o,"scan says another disk, exit 2")
    e,o=cli("backup",db,blue.root,"--scan"); ok(e==2,"backup --scan exit 2")
    cli("need",db); cli("status",db); cli("roots",db)
    cli("restore",db,W/"ltout","--drive",blue.root); got=names(W/"ltout")
    n=sum(got.get(k)==v for k,v in want.items()); ok(n==len(want),f"restored as on the real disk: {n} of {len(want)}")
    print("== the window open while the real disk comes back under another letter")
    a=App(db,wait=12); press(a,"Leave it for now"); ui(a,"lt-2-before-back")
    back(real,"Real1"); time.sleep(5); press(a,"Not now"); root=Path(real.root)/"Photos"; print(root,root.exists()); time.sleep(12); ui(a,"lt-3-real-back-window-open"); a.close()
    e,o=cli("roots",db); ok(str(root)[:2] in o,"the open window followed the disk")
    made(root/"2025",100,110)
    e,o=cli("backup",db,blue.root,"--scan"); ok(not compare(blue,root),"everything on the real disk is backed up")
    e,o=cli("roots",db); ok(str(root) in o,"root follows its disk to its new letter")
    a=App(db,wait=14); ui(a,"lt-4-after"); a.close()
    for d in (real,old,blue): d.delete()

def replaced():
    """the disk was really replaced: by a clone of the files (all there), and by an older restore the person says yes to"""
    a1=Drive("Src2","ntfs",300); b=Drive("New2","ntfs",300); c=Drive("Older2","ntfs",300); blue=Drive("Blue2","ntfs",1200); L=a1.letters[0]
    root=Path(a1.root)/"Photos"; made(root,0,60)
    subprocess.run(["robocopy",str(root),str(Path(c.root)/"Photos"),"/E","/COPY:DAT","/NFL","/NDL","/NJH","/NJS"])
    made(root,60,100)
    db=W/"rp.brodalf"; cli("new",db,root,quiet=True); cli("scan",db,quiet=True); cli("drive",db,blue.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,blue.root,quiet=True)
    subprocess.run(["robocopy",str(root),str(Path(b.root)/"Photos"),"/E","/COPY:DAT","/NFL","/NDL","/NJH","/NJS"])
    a1.unplug(); letter(b,L)
    e,o=cli("scan",db); ok(e==2 and "another disk" in o,"a new disk with a whole copy is held too")
    cli("root-move",db,"Photos",Path(b.root)/"Photos"); e,o=cli("scan",db); ok(e==0,"one answer, and it goes on")
    b.unplug(); letter(c,L)
    e,o=cli("scan",db); ok(e==2 and "another disk" in o,"an older copy is held")
    a=App(db,wait=14); t=ui(a,"rp-1-question"); ok(press(a,"Its files are on this disk now"),"the window's answer is there"); time.sleep(6); ui(a,"rp-2-answered"); a.close()
    e,o=cli("scan",db); ok("another disk" not in o,"held no longer after the answer")
    b.plug() if False else None
    for d in (a1,b,c,blue): d.delete()

def adopted():
    src=Drive("Phot3","ntfs",300); man=Drive("Man3","ntfs",300); blue=Drive("Blu3","ntfs",1200)
    root=Path(src.root)/"Photos"; made(root,0,100)
    db=W/"ad.brodalf"; cli("new",db,root,quiet=True); cli("scan",db,quiet=True); cli("drive",db,blue.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,blue.root,quiet=True)
    shutil.copytree(root,Path(man.root)/"Photos"); L=src.letters[0]
    src.unplug(); a=App(db,wait=14); ui(a,"ad-1-away"); a.close()
    e,o=cli("scan",db); e,r=cli("roots",db); ok(str(man.root)+"Photos" not in r.splitlines()[0],"root was not moved to the copy")
    print("== the person says yes, the copy is the root now"); cli("root-move",db,"Photos",Path(man.root)/"Photos"); e,o=cli("scan",db); ok(e==0,"scan of the copy")
    letter(blue,L); print("the backup drive has the letter",L,"now"); back(src,"Phot3")
    root=Path(src.root)/"Photos"; made(root/"sorted",100,110)
    for i in range(50): os.replace(root/f"p{i}.jpg",root/"sorted"/f"p{i}.jpg")
    e,o=cli("scan",db); ok(str(root).lower() in o.lower() and e==2,"scan says the old folder is back, reorganised, at "+str(root))
    a=App(db,wait=14); t=ui(a,"ad-2-back"); ok(press(a,"Back up "+str(root)),"the window goes back to the real folder"); time.sleep(6); ui(a,"ad-3-answered"); a.close()
    e,o=cli("backup",db,blue.root,"--scan"); ok(not compare(blue,root),"all of the real folder backed up")
    for d in (src,man,blue): d.delete()

def exfat():
    src=Drive("T7","exfat",600); blue=Drive("Blue4","ntfs",1200)
    root=Path(src.root)/"Stuff"; root.mkdir()
    for n,sz in [("My Volume",3_000_000),("Vault",5_000_000),("song.mp3",300_000),("mapped.dat",200_000),("other.txt",50)]: (root/n).write_bytes(os.urandom(sz))
    for i in range(60): (root/f"IMG_{i:04}.jpg").write_bytes(os.urandom(150_000+i))
    for f in root.iterdir(): os.utime(f,(1.7e9,1.7e9))
    time.sleep(3); db=W/"ex.brodalf"; first={f.name:sha(f) for f in root.iterdir()}
    cli("new",db,root); cli("scan",db); cli("drive",db,blue.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,blue.root,quiet=True)
    inplace(root/"My Volume",1000,os.urandom(500000)); inplace(root/"Vault",4096,os.urandom(1000000)); inplace(root/"song.mp3",50,b"New Artist")
    for i in range(10): inplace(root/f"IMG_{i:04}.jpg",200,b"2024:05:06 07:08:09")
    mm(root/"mapped.dat",50,b"written through a memory map")
    src.unplug(); src.plug(); time.sleep(3)
    lang("en"); a=App(db,wait=14); ui(a,"ex-1-window"); a.close()
    inplace(root/"IMG_0020.jpg",200,b"2024:05:06 07:08:09"); lang("de"); a=App(db,wait=14); ui(a,"ex-2-window-de"); a.close(); lang("en")
    e,o=cli("status",db); e,o=cli("roots",db); e,o=cli("backup",db,blue.root,"--scan"); cli("need",db)
    ok(not compare(blue,root),"all edits that kept size and date are on the drive")
    cli("scan",db)
    inplace(root/"IMG_0030.jpg",200,b"damaged or edited"); e,o=cli("scan",db); ok("IMG_0030.jpg" in o,"the scan names the file")
    e,o=cli("versions",db,"Stuff/IMG_0001.jpg")
    have={sha(x) for x in Path(blue.root).rglob("*") if "System Volume Information" not in str(x) and x.is_file()}; ok(all(h in have for h in first.values()),"every earlier content is still on the drive")
    src.delete(); blue.delete()

def speed():
    big=Drive("Big","ntfs",4000); root=Path(big.root)/"many"
    t=time.time()
    for d in range(400):
        p=root/f"d{d}"; p.mkdir(parents=True)
        for i in range(500): (p/f"f{i}").write_bytes(b"%d %d"%(d,i))
    print("200,000 files made in",round(time.time()-t),"s"); r={}
    for w in ("base","new"):
        exe=str(HERE/f"{w}-cli.exe"); db=W/f"sp-{w}.brodalf"
        for a in (["new",str(db),str(root)],["scan",str(db)],["scan",str(db)]): subprocess.run([exe,*a],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,stdin=subprocess.DEVNULL)
        r[w]=[]
    for k in range(9):
        for w in (("base","new") if k%2 else ("new","base")):
            t=time.time(); subprocess.run([str(HERE/f"{w}-cli.exe"),"scan",str(W/f"sp-{w}.brodalf")],stdout=subprocess.DEVNULL,stdin=subprocess.DEVNULL); r[w].append(time.time()-t)
    for w in r: print(w,"median",round(sorted(r[w])[4],3),"min",round(min(r[w]),3),[round(x,2) for x in r[w]])
    big.delete()

for f in (letter_taken,adopted): step(f)
print("\nFAILS:",FAILS)
