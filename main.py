from story import *
import threading
sys.stderr=sys.stdout
DBP.parent.mkdir(parents=True,exist_ok=True)
E={"BRODALF_PASSPHRASE":"correct-horse-9","BRODALF_NEW_PASSPHRASE":"correct-horse-9"}
TMPD=Path("C:/lab-tmp"); TMPD.mkdir(exist_ok=True)
def sealed(n): return 40+n+(n//65536+1)*16
R=random.Random(7); size=[100000]
def data():
    size[0]+=R.randint(1,60); return R.randbytes(size[0])
def step(fn):
    print(f"\n======== {fn.__name__}",flush=True)
    try: fn()
    except Exception: traceback.print_exc(file=sys.stdout)
def names(root):
    r={}
    for a,_,fn in os.walk(root+"BRODALF"):
        for f in fn:
            p=os.path.join(a,f)
            if a.count("\\")<4 and re.match(r"catalog-r|checksums-r|newest-|BRODALF|READ|read-again|brodalf",f): continue
            r[os.path.relpath(p,root)]=p
    return r
def story(kind,fs):
    print("########",kind,fs); enc=[] if kind=="plain" else ["--encrypt","--hide-names"]
    e=E if enc else {}
    db=DBP.parent/f"{kind}.brodalf"; pc=Path(f"C:/Users/Public/pc-{kind}/Documents")
    def put(rel,b):
        p=pc/rel; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b)
    for i in range(40): put(f"a/old{i}.dat",data())
    red=Drive("Red-"+kind[:3],mb=1500,fs=fs); blue=Drive("Blue-"+kind[:3],mb=1500,fs="ntfs")
    cli("new",db,pc,env=e)
    for d in (red,blue): cli("drive",db,d.root,d.label,"--new",*enc,env=e)
    cli("backup",db,red.root,blue.root,"--scan",env=e); blue.unplug()
    for i in range(1500): put(f"b{i%7}/new{i}.dat",data())
    for i in range(0,40,2): put(f"a/old{i}.dat",data())
    cli("scan",db,env=e)
    for i in range(0,1500,9): put(f"b{i%7}/new{i}.dat",data())   # edited after the scan
    before=len(names(red.root)); env=dict(os.environ); env.update(e)
    log=open(TMPD/f"{kind}.txt","wb"); p=subprocess.Popen([CLI,"backup",str(db),red.root],stdin=subprocess.DEVNULL,stdout=log,stderr=log,env=env)
    end=time.time()+300
    while time.time()<end and p.poll() is None:
        n=names(red.root); done=sum(not k.endswith(".brodalf-tmp") for k in n)-before
        if done>=700: break
    print("pulled at",done,"named,",len(n)-done-before,"temp; ran still:",p.poll() is None,flush=True)
    diskpart([f'select vdisk file="{red.vhd}"',"detach vdisk"])
    p.wait(120); log.close(); print(open(TMPD/f"{kind}.txt",encoding="utf-8",errors="replace").read()[-2500:],"exit",p.returncode)
    # the PC is lost
    want={str(x.relative_to(pc)).replace("\\","/"):x.read_bytes() for x in pc.rglob("*") if x.is_file()}
    want={k:(len(v),hashlib.sha256(v).hexdigest()) for k,v in want.items()}
    shutil.move(str(pc.parent),str(pc.parent)+"-lost"); shutil.move(str(db),str(db)+".lost")
    red._wait(False); red.plug(); time.sleep(2)
    n=names(red.root); have=set(); tmps=0
    for k,x in n.items():
        b=Path(x).read_bytes(); t=k.endswith(".brodalf-tmp"); tmps+=t
        if enc:
            if b.strip(b"\0") and b[-16:]!=bytes(16): have.add(len(b))
        else: have.add(hashlib.sha256(b).hexdigest())
    whole={k for k,(s,h) in want.items() if (sealed(s) if enc else h) in have}
    print("on the drive after the pull:",len(n),"files,",tmps,"temp;",[x for x in os.listdir(next(Path(red.root+"BRODALF").iterdir())) if x.startswith("read-again")],"; whole last versions there:",len(whole),"of",len(want),flush=True)
    cli("--json","leftovers",db.parent/"none.brodalf",red.root,env=e) if 0 else None
    def back(name,d):
        out=TMPD/f"back-{kind}-{name}"
        cli("restore",d,out,"--root","Documents",env=e)
        got={str(x.relative_to(out)).replace("\\","/"):hashlib.sha256(x.read_bytes()).hexdigest() for x in out.rglob("*") if x.is_file()}
        base=out/"Documents"
        got={k.split("Documents/",1)[-1]:v for k,v in got.items()}
        miss=[k for k in sorted(whole) if got.get(k)!=want[k][1]]
        print(f"RESULT {kind} {name}: {len(whole)-len(miss)} of {len(whole)} whole ones back; missing: {miss[:20]}",flush=True)
    # 1. the window: a database from the older drive, then the newer one is plugged in
    if name_ok:=True:
        copy=TMPD/f"red-{kind}.vhdx"; red.unplug(); shutil.copy(red.vhd,copy)
    blue.plug(); time.sleep(1); rec=DBP.parent/f"{kind}-blue.brodalf"
    cli("recover",blue.root,rec,env=e)
    if not enc:
        # a file of a person at the place of one, on the drive
        red.plug(); y=[x for k,x in names(red.root).items() if not k.endswith("-tmp") and "\\b1\\" in k][0]; Path(y).write_bytes(b"changed by hand "*3000); print("changed by hand:",y); red.unplug(); time.sleep(1)
    os.environ.update(e)
    app=App(str(rec),wait=6); app.shot(kind+"-1-blue")
    red.plug(); time.sleep(8); app.shot(kind+"-2-red-plugged"); print(app.texts()[-5000:]); [print(app.texts(d)[:3000]) for d in app.dialogs()]
    for t in ("Not now","Later"):
        for d in app.dialogs():
            try: app.button(t,d); print("pressed",t)
            except Exception: pass
    time.sleep(2); app.shot(kind+"-3-declined"); print(app.texts()[-4000:])
    try: app.button("Bring in what"); time.sleep(3); app.shot(kind+"-4-bring")
    except Exception as x: print("no button:",x)
    for i in range(6):
        ds=app.dialogs()
        if not ds: break
        for d in ds:
            print(app.texts(d)[:3000]); app.shot(f"{kind}-5-dlg{i}")
            for t in ("Bring in","Continue","OK","Not now","Later","Close"):
                try: app.button(t,d); print("pressed",t); break
                except Exception: pass
            else: app.keys("{ENTER}")
        time.sleep(6)
    app.shot(kind+"-6-after"); print(app.texts()[-5000:])
    try: app.button("Show"); time.sleep(3); app.shot(kind+"-7-show"); [print(app.texts(d)[:3000]) for d in app.dialogs()]; app.keys("{ESC}")
    except Exception as x: print("no show:",x)
    app.close()
    cli("status",rec,env=e); cli("need",rec,env=e); cli("leftovers",rec,red.root,env=e)
    back("window",rec)
    # 2. the drive as it was after the pull: recovered straight from it
    red.unplug(); blue.unplug(); shutil.copy(copy,red.vhd); red.plug(); time.sleep(2)
    r2=DBP.parent/f"{kind}-red.brodalf"; cli("recover",red.root,r2,env=e); back("direct",r2)
    cli("check",r2,red.root,env=e); cli("leftovers",r2,red.root,env=e)
    red.delete()
    for k in e: os.environ.pop(k,None)
@step
def plain(): story("plain","exfat")
@step
def encrypted(): story("encrypted","ntfs")
