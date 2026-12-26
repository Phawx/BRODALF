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


def ui(a,name):
    a.shot(name)
    t=[c.window_text() for c in a.win.descendants() if c.is_visible() and c.window_text().strip()]
    print("  window says:", [x for x in t if len(x)>12][:40])
    for d in a.dialogs(): print("  dialog:", d.window_text(), [c.window_text() for c in d.descendants() if c.window_text().strip()][:12])
def letter(d,new):
    ps(f"Get-Partition -DriveLetter {d.letters[0]} | Set-Partition -NewDriveLetter {new}"); d.letters=[new]; time.sleep(2)
def made(root,a,b):
    root.mkdir(parents=True,exist_ok=True)
    for i in range(a,b): (root/f"p{i}.jpg").write_bytes(os.urandom(3000+i))
def names(root): return {str(f.relative_to(root)):sha(f) for f in root.rglob("*") if f.is_file()}

def letter_taken(r):
    """two external disks: Photos (the real one) and Old (a copy of the folder made by hand some time ago)"""
    real=Drive("Real%d"%r,"ntfs",300); old=Drive("Old%d"%r,"ntfs",300); blue=Drive("Blue%d"%r,"ntfs",1200); L=real.letters[0]
    root=Path(real.root)/"Photos"; made(root/"2023",0,90); shutil.copytree(root,Path(old.root)/"Photos")
    made(root/"2024",90,100)
    for i in range(3): open(root/"2023"/f"p{i}.jpg","ab").write(b"edited later")
    db=W/f"lt{r}.brodalf"; cli("new",db,root,quiet=True); cli("scan",db); cli("drive",db,blue.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,blue.root,quiet=True)
    want=names(root)
    print("== the real disk is unplugged; the old one is plugged in and Windows gives it the letter",L)
    real.unplug(); letter(old,L)
    a=App(db,wait=14); ui(a,f"lt{r}-1-old-has-the-letter"); a.close()
    cli("backup",db,blue.root,"--scan"); cli("need",db)
    cli("restore",db,W/f"ltout{r}","--drive",blue.root); got=names(W/f"ltout{r}")
    print("restored as it was on the real disk:",sum(got.get(k)==v for k,v in want.items()),"of",len(want))
    print("== the real disk comes back as another letter; new pictures on it")
    f=_letters_free(); diskpart([f'select vdisk file="{real.vhd}"',"attach vdisk"]); time.sleep(3); real.letters=[f] if not os.path.exists(real.root) or real.letters[0]==L else real.letters
    print(ps("Get-Volume | Format-Table DriveLetter,FileSystemLabel | Out-String"))
    ps(f"Get-Volume -FileSystemLabel Real{r} | Get-Partition | Set-Partition -NewDriveLetter {f}"); real.letters=[f]; time.sleep(2)
    root=Path(real.root)/"Photos"; print(root, root.exists()); made(root/"2025",100,110)
    cli("backup",db,blue.root,"--scan"); cli("need",db)
    a=App(db,wait=14); ui(a,f"lt{r}-2-real-back-elsewhere"); a.close()
    for d in (real,old,blue): d.delete()
def _letters_free():
    from lab import _letters
    return _letters(1)[0]
def adopted(r):
    src=Drive("Phot%d"%r,"ntfs",300); man=Drive("Man%d"%r,"ntfs",300); blue=Drive("Blu%d"%r,"ntfs",1200)
    root=Path(src.root)/"Photos"; made(root,0,100)
    db=W/f"ad{r}.brodalf"; cli("new",db,root,quiet=True); cli("scan",db,quiet=True); cli("drive",db,blue.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,blue.root,quiet=True)
    shutil.copytree(root,Path(man.root)/"Photos"); L=src.letters[0]
    src.unplug(); a=App(db,wait=14); ui(a,f"ad{r}-1-away"); a.close()
    letter(blue,L); print("the backup drive has the letter",L,"now"); f=_letters_free()
    diskpart([f'select vdisk file="{src.vhd}"',"attach vdisk"]); time.sleep(3); ps(f"Get-Volume -FileSystemLabel Phot{r} | Get-Partition | Set-Partition -NewDriveLetter {f}"); src.letters=[f]; time.sleep(2)
    root=Path(src.root)/"Photos"; print(root,root.exists()); made(root,100,110)
    cli("backup",db,blue.root,"--scan"); cli("need",db); cli("roots",db)
    a=App(db,wait=14); ui(a,f"ad{r}-2-back"); a.close()
    for d in (src,man,blue): d.delete()
def lt1(): letter_taken(1)
def lt2(): letter_taken(2)
def ad1(): adopted(1)
for f in (lt1,lt2,ad1): step(f)
