from story import *
PWD="correct horse"
def drive_dialogs(a,name,path=None,steps=9,wait=4):
    """answers whatever comes: a passphrase box gets the passphrase, a file dialog the path, else the default button"""
    seen=0
    for i in range(steps):
        ds=a.dialogs(); a.shot(f"{name}-{i}")
        if not ds: seen+=1
        if seen>1: break
        for d in ds: print(f"--- {name} {i}:",a.texts(d)[:2500])
        if ds:
            d=ds[0]; ed=[c for c in d.descendants() if c.class_name()=="Edit" and c.is_visible()]
            t=" ".join(c.window_text() for c in d.descendants())
            if "File &name" in t or "File name" in t or any(c.class_name()=="DUIViewWndClassName" for c in d.descendants()): d.set_focus(); time.sleep(.3); a.keys((path or "")+"{ENTER}")
            elif ed and "assphrase" in t: ed[0].set_focus(); time.sleep(.2); a.keys(PWD.replace(" ","{SPACE}")+"{ENTER}")
            else:
                try:
                    u=a.uia(d); names=[x.window_text() for x in u.descendants(control_type="Button")]+[x.window_text() for x in u.descendants(control_type="Text")]; print("   uia:",names)
                except Exception as e: print("uia",e)
                d.set_focus(); a.keys("{ENTER}")
        time.sleep(wait)

def window_recover(top,name,pw):
    global PWD; PWD=pw
    a=App(None,wait=5)
    try:
        a.win.set_focus(); a.keys("%f"); time.sleep(.6); a.keys("r"); time.sleep(3)
        drive_dialogs(a,name,path=str(top/(name+".brodalf")),steps=14,wait=5)
        a.shot(name+"-end"); print("\n".join(l[:2500] for l in a.texts().split("\n") if any(x in l for x in("id=125","id=123","id=102","id=160"))))
        for s in ("1 warning","2 warnings","3 warnings","4 warnings"):
            try: a.button(s); break
            except Exception: pass
        a.shot(name+"-warnings")
    except Exception: traceback.print_exc(file=sys.stdout)
    a.p.kill(); time.sleep(1)

def bigfile(n,cut):
    rnd=random.Random(n); top=W/f"b{n}"; pc=top/"pc"; (pc/"docs").mkdir(parents=True); db=top/"my.brodalf"
    for i in range(1,13): (pc/f"docs/o{i}.txt").write_text(f"file {i}")
    P=pc/"docs/project.psd"; P.write_bytes(rnd.randbytes(150<<20)); first=sha(P)
    r=Drive(f"Red{n}",fs="ntfs" if n%2 else "exfat",mb=4000); cli("new",db,pc/"docs",quiet=True); cli("scan",db,quiet=True); cli("target",db,1,quiet=True); cli("drive",db,r.root,"Red",quiet=True); cli("backup",db,r.root)
    time.sleep(1); P.write_bytes(b"".join(rnd.randbytes(100<<20) for _ in range(9))); second=sha(P)
    p=bg("backup",db,r.root,"--scan"); when(p,r.root,40)
    if cut=="unplug": r.unplug(); done(p); r.plug()
    else: kill(p); done(p)
    on=tree(r.root); print("on the drive: the first project.psd",first in on.values(),", the last one",second in on.values(), "left aside", any("tmp" in k for k in on), [k.split("/",2)[2] for k in on if "project" in k])
    lost=top/"lost"; lost.mkdir(); shutil.move(str(pc),str(lost/"pc")); 
    for f in top.glob("my.brodalf*"): shutil.move(str(f),str(lost/f.name))
    (pc/"docs").mkdir(parents=True)
    for i in range(1,9): shutil.copy2(lost/f"pc/docs/o{i}.txt",pc/"docs")
    k=top/"new.brodalf"; cli("recover",r.root,k); cli("restore",k,top/"out"); got=tree(top/"out"); print("RESTORED project.psd:",{None:"NOT THERE",first:"the first version",second:"the last"}.get(got.get("project.psd"),"other"),"| files:",sorted(got))
    rc=cli("catch-up",k); P2=pc/"docs/project.psd"; print("CAUGHT UP project.psd:",{None:"NOT THERE",first:"the first version",second:"the last"}.get(sha(P2) if P2.exists() else None,"other")); cli("need",k); cli("deleted",k); shutil.rmtree(pc/"docs"); (pc/"docs").mkdir()
    for i in range(1,9): shutil.copy2(lost/f"pc/docs/o{i}.txt",pc/"docs")
    if n==1:
        window_recover(top,"w-big","x")
    shutil.rmtree(pc)   # control: the folder is not there at all on the new PC
    k=top/"control.brodalf"; cli("recover",r.root,k); cli("restore",k,top/"out2"); got=tree(top/"out2"); print("CONTROL project.psd:",{None:"NOT THERE",first:"the first version",second:"the last"}.get(got.get("project.psd"),"other")); r.delete(); shutil.rmtree(top,ignore_errors=True)

def hidden(n,cut):
    """encrypted, hidden names: a file edited, a new one, the backup cut off with the first of its files; the folder partly back"""
    global PWD
    rnd=random.Random(n); top=W/f"h{n}"; pc=top/"pc"; (pc/"docs").mkdir(parents=True); db=top/"my.brodalf"; os.environ["BRODALF_PASSPHRASE"]="correct horse"; os.environ["BRODALF_NEW_PASSPHRASE"]="correct horse"
    for i in range(1,13): (pc/f"docs/o{i}.txt").write_text(f"file {i}")
    P=pc/"docs/thesis.txt"; P.write_text("chapters 1 to 9"); first=sha(P)
    r=Drive(f"Hid{n}",fs="exfat" if n%2 else "ntfs",mb=4000); cli("new",db,pc/"docs",quiet=True); cli("target",db,1,quiet=True); cli("scan",db,quiet=True); cli("drive",db,r.root,"Red","--encrypt","--hide-names"); cli("backup",db,r.root)
    time.sleep(1); P.write_text("chapters 1 to 10, longer"); (pc/"docs/a-video.mp4").write_bytes(rnd.randbytes(100<<20)*8)
    p=bg("backup",db,r.root,"--scan"); when(p,r.root,40)
    if cut=="unplug": r.unplug(); done(p); r.plug()
    else: kill(p); done(p)
    print("on the drive:",sorted((k,os.path.getsize(os.path.join(r.root,k))) for k in tree(r.root)))
    lost=top/"lost"; lost.mkdir(); shutil.move(str(pc),str(lost/"pc"))
    for f in top.glob("my.brodalf*"): shutil.move(str(f),str(lost/f.name))
    def part():
        shutil.rmtree(pc,ignore_errors=True); (pc/"docs").mkdir(parents=True)
        for i in range(1,9): shutil.copy2(lost/f"pc/docs/o{i}.txt",pc/"docs")
    part(); k=top/"new.brodalf"; cli("recover",r.root,k); cli("restore",k,top/"out"); print("RESTORED",sorted(tree(top/"out")), tree(top/"out").get("thesis.txt")==first)
    cli("catch-up",k); print("HERE",sorted(tree(pc/"docs")), sha(P)==first if P.exists() else None); cli("need",k); cli("scan",k); cli("deleted",k)
    part(); k2=top/"w.brodalf"; cli("recover",r.root,k2)
    a=App(k2,wait=8)
    try:
        for i in range(3):
            a.shot(f"w-hid{n}-{i}"); ds=a.dialogs(); print([d.window_text() for d in ds])
            for d in ds:
                ed=[c for c in d.descendants() if c.class_name()=="Edit" and c.is_visible()]
                if ed: ed[0].set_focus(); time.sleep(.2); a.keys(PWD.replace(" ","{SPACE}")+"{ENTER}"); time.sleep(3)
                else: d.set_focus(); a.keys("{ESC}"); time.sleep(2)
        try: a.button("Bring them")
        except Exception as e: print(e)
        for i in range(3,8):
            time.sleep(2); a.shot(f"w-hid{n}-{i}"); ds=a.dialogs(); print([d.window_text() for d in ds])
            for d in ds:
                ed=[c for c in d.descendants() if c.class_name()=="Edit" and c.is_visible()]
                d.set_focus(); a.keys((PWD.replace(" ","{SPACE}") if ed else "")+"{ENTER}"); time.sleep(3)
        print("WINDOW: here now",sorted(tree(pc/"docs")), P.read_text() if P.exists() else None)
        for t in ("Show it","Show them"):
            try: a.button(t); break
            except Exception as e: print(e)
        time.sleep(2); a.shot(f"w-hid{n}-ask")
    except Exception: traceback.print_exc(file=sys.stdout)
    a.p.kill(); r.delete(); shutil.rmtree(top,ignore_errors=True)
step("big5",bigfile,5,"unplug"); step("hid1",hidden,1,"kill"); step("hid2",hidden,2,"unplug")
