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


def ui(a,name):
    a.shot(name)
    t=[c.window_text() for c in a.win.descendants() if c.is_visible() and c.window_text().strip()]
    print("  window says:", [x for x in t if len(x)>12][:40])
    for d in a.dialogs(): print("  dialog:", d.window_text(), [c.window_text() for c in d.descendants() if c.window_text().strip()][:12])

def tags_with_real_dates():
    """an exFAT work disk (a new Samsung T7 comes so): photo dates shifted / a rating set by a tool that keeps the file's date"""
    src=Drive("T7","exfat",300); b1=Drive("Blue","ntfs",1200); b2=Drive("Red","ntfs",1200)
    root=Path(src.root)/"Photos"; root.mkdir()
    for i in range(60): (root/f"IMG_{i:04}.jpg").write_bytes(os.urandom(150_000+i))
    (root/"Vault").write_bytes(os.urandom(5_000_000))
    for f in root.iterdir(): os.utime(f,(1.7e9,1.7e9))
    db=W/"t7.brodalf"; time.sleep(3)
    cli("new",db,root); cli("scan",db)
    for d,n in ((b1,"Blue"),(b2,"Red")): cli("drive",db,d.root,n,quiet=True); cli("backup",db,d.root,quiet=True)
    for i in range(10): inplace(root/f"IMG_{i:04}.jpg",200,b"2024:05:06 07:08:09")
    inplace(root/"Vault",4096,os.urandom(1_000_000)); time.sleep(3)
    a=App(db,wait=12); ui(a,"t7-verdict"); a.close()
    cli("backup",db,b1.root,"--scan"); cli("backup",db,b2.root); cli("need",db); cli("status",db)
    print("== PC's exFAT disk dies; restore"); want={f.name:sha(f) for f in root.iterdir()}; src.delete()
    cli("restore",db,W/"t7out","--drive",b1.root,"--drive",b2.root)
    print("restored but not as they were on the disk:",[n for n,h in want.items() if sha(W/"t7out"/n)!=h])
    b1.delete(); b2.delete()

def junction():
    b=Drive("Blu3","ntfs",1200); other=Drive("Data","ntfs",600); root=W/"jdocs"; (root/"big").mkdir(parents=True); (root/"small").mkdir()
    for i in range(20): (root/"big"/f"b{i}.txt").write_text(f"b{i}"); (root/"small"/f"s{i}.txt").write_text(f"s{i}")
    db=W/"j.brodalf"; cli("new",db,root,quiet=True); cli("scan",db,quiet=True); cli("drive",db,b.root,"Blue",quiet=True); cli("target",db,1,quiet=True); cli("backup",db,b.root,quiet=True)
    shutil.move(str(root/"big"),other.root+"big"); subprocess.run(["cmd","/c","mklink","/J",str(root/"big"),other.root+"big"])
    (root/"big"/"new.txt").write_text("new work")
    cli("scan",db); cli("need",db)
    a=App(db,wait=12); ui(a,"junction"); a.close(); b.delete(); other.delete()

def timezone():
    b=Drive("F32","fat32",1200); e=Drive("EXF","exfat",1200); root=W/"tz"; root.mkdir()
    for i in range(40): (root/f"f{i}.txt").write_text(f"file {i}")
    db=W/"tz.brodalf"; cli("new",db,root,quiet=True); cli("scan",db,quiet=True)
    for d,n in ((b,"Fat"),(e,"Ex")): cli("drive",db,d.root,n,quiet=True); cli("backup",db,d.root,quiet=True)
    print(ps("tzutil /s 'Tokyo Standard Time'; tzutil /g"))
    for d in (b,e): d.unplug(); d.plug()
    cli("need",db); cli("check",db,b.root); cli("check",db,e.root); cli("scan",db); cli("backup",db,b.root)
    ps("tzutil /s UTC"); b.delete(); e.delete()

def pulled_out():
    import threading
    root=W/"many"; root.mkdir()
    for i in range(3000): (root/f"f{i}.bin").write_bytes(os.urandom(20000+i))
    want={f.name:sha(f) for f in root.iterdir()}
    for fs in ("exfat","ntfs"):
        d=Drive("Pull"+fs[0],fs,1200); db=W/f"pull{fs}.brodalf"; cli("new",db,root,quiet=True); cli("scan",db,quiet=True); cli("drive",db,d.root,"Pull",quiet=True); cli("target",db,1,quiet=True)
        for r in range(3):
            p=subprocess.Popen([CLI,"backup",str(db),d.root],stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(.6+r*.7)
            try: d.unplug()
            except Exception as x: print(x)
            o=p.communicate(timeout=120)[0].decode("utf-8","replace"); print(o[-700:]); print("[exit",p.returncode,"]"); time.sleep(1); d.plug(); time.sleep(2)
            cli("export",db,W/f"p{fs}{r}.csv",quiet=True); rc,o=cli("need",db)
            have={sha(x) for x in Path(d.root).rglob("*.bin")}
            print(f"  {fs} round {r}: whole on the drive: {sum(h in have for h in want.values())} of {len(want)}")
        cli("check",db,d.root); cli("backup",db,d.root); cli("need",db); have={sha(x) for x in Path(d.root).rglob("*.bin")}; print("  at the end whole:",sum(h in have for h in want.values())); d.delete()

for f in (tags_with_real_dates,junction,timezone,pulled_out): step(f)
