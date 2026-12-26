from story import *
PW={"BRODALF_NEW_PASSPHRASE":"correct horse","BRODALF_PASSPHRASE":"correct horse"}
def run(kind,fs1,fs2):
    os.environ.pop("BRODALF_PASSPHRASE",None)
    rnd=random.Random(kind); top=W/kind; pc=top/"pc"; make(pc,200,20,12,rnd); db=top/"my.brodalf"
    enc=[] if kind=="plain" else ["--encrypt"]+(["--hide-names"] if kind=="hidden" else [])
    if enc: os.environ.update(PW)
    red=Drive("Red"+kind[:3],fs=fs1,mb=900); blue=Drive("Blue"+kind[:3],fs=fs2,mb=900)
    cli("new",db,pc/"docs",pc/"pics"); cli("scan",db)
    if enc: cli("passphrase",db)
    cli("drive",db,red.root,"Red",*enc)
    p=bg("backup",db,red.root); time.sleep(1.0); red.unplug(); done(p)
    cli("need",db); red.plug(); cli("status",db); cli("need",db)
    # rename + delete + edit in between
    os.rename(pc/"pics/p3.jpg",pc/"pics/holiday.jpg"); lost1=sha(pc/"pics/p4.jpg"); (pc/"docs/f1/n21.txt").write_text("edited"); os.remove(pc/"docs/f0/n3.txt")
    p=bg("backup",db,red.root,"--scan"); time.sleep(1.2); subprocess.run(["taskkill","/F","/PID",str(p.pid)]); done(p)
    cli("status",db); cli("backup",db,red.root,"--scan"); cli("check",db,red.root); cli("leftovers",db,red.root)
    if not enc: held("after red",pc,red.root)
    cli("drive",db,blue.root,"Blue",*enc)
    cli("backup",db,blue.root)
    # work, backup cut twice on red
    for i in range(5,9): (pc/f"pics/p{i}.jpg").write_bytes(rnd.randbytes(12<<20))
    for i in range(100,140): (pc/f"docs/f{i//20}/n{i}.txt").write_bytes(b"week2 %d"%i)
    p=bg("backup",db,red.root,"--scan"); time.sleep(.9); red.unplug(); done(p); red.plug()
    p=bg("backup",db,red.root,"--scan"); time.sleep(.6); subprocess.run(["taskkill","/F","/PID",str(p.pid)]); done(p)
    if not enc: held("after two cuts",pc,red.root,blue.root)
    want=tree(pc); inred=set(shas(red.root))
    # the PC is gone: recover from the older drive first
    shutil.move(str(pc),str(top/"oldpc")); shutil.move(str(db),str(top/"old.brodalf")); red.unplug()
    n=top/"new.brodalf"
    cli("recover",blue.root,n); cli("status",n); cli("restore",n,top/"r1"); 
    red.plug(); cli("status",n); cli("need",n); cli("take-in",n,red.root); cli("status",n); cli("restore",n,top/"r2")
    got={}
    for t in ("r2",):
        if (top/t).exists(): got=tree(top/t); compare(kind+" "+t,want,got)
    if not enc: print("of those different or missing, whole on Red:",[k for k in want if got.get(k)!=want[k] and want[k] in inred])
    cli("check",n,red.root); cli("check",n,blue.root)
    red.delete(); blue.delete()
step("plain",run,"plain","ntfs","exfat"); step("hidden",run,"hidden","exfat","ntfs")
def small():
    rnd=random.Random(5); top=W/"small"; pc=top/"pc"; make(pc,100,12,12,rnd); db=top/"s.brodalf"
    s=Drive("Tiny",fs="fat32",mb=120); cli("new",db,pc/"docs",pc/"pics"); cli("scan",db); cli("drive",db,s.root,"Tiny"); cli("backup",db,s.root); cli("need",db); cli("status",db)
    # something else fills it, then work goes on
    free=shutil.disk_usage(s.root).free; (Path(s.root)/"movie.bin").write_bytes(b"x"*max(0,free-200000))
    for i in range(30): (pc/f"docs/f{i//20}/n{i}.txt").write_bytes(rnd.randbytes(20000))
    cli("backup",db,s.root,"--scan"); cli("need",db); cli("status",db); cli("check",db,s.root)
    os.remove(Path(s.root)/"movie.bin"); cli("backup",db,s.root,"--scan"); cli("at-risk",db); held("tiny",pc,s.root); s.delete()
step("small",small)
def win():
    rnd=random.Random(6); top=W/"win"; pc=top/"pc"; make(pc,100,20,20,rnd); db=top/"w.brodalf"
    r=Drive("WinRed",fs="ntfs",mb=900); cli("new",db,pc/"docs",pc/"pics"); cli("scan",db); cli("drive",db,r.root,"WinRed")
    a=App(db,wait=6); a.shot("w1"); print(a.menus()); print(a.texts())
    for b in ("Back up",):
        step("press",a.button,b); time.sleep(1.2); a.shot("w2-running"); r.unplug(); time.sleep(3); a.shot("w3-unplugged"); 
        for d in a.dialogs(): print(a.texts(d))
        print(a.texts())
    r.plug(); time.sleep(4); a.shot("w4-plugged"); print(a.texts()); 
    for d in a.dialogs(): print(a.texts(d))
    a.p.kill(); cli("status",db); r.delete()
step("win",win)
