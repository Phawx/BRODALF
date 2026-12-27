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
def base(kind,weeks,change,image):
    os.environ.update({"BRODALF_NEW_PASSPHRASE":"correct horse","BRODALF_PASSPHRASE":"correct horse"}); top=W/kind; pc=top/"pc"; (pc/"docs").mkdir(parents=True); db=top/"my.brodalf"
    for i in range(1,8): (pc/f"docs/o{i}.txt").write_text(f"file {i} first")
    r=Drive("R"+kind[:5],fs="ntfs",mb=1500); cli("new",db,pc/"docs",quiet=True); cli("scan",db,quiet=True); cli("target",db,1,quiet=True); cli("passphrase",db,quiet=True)
    cli("drive",db,r.root,"Red","--encrypt",*(["--hide-names"] if "hide" in kind else []),quiet=True); cli("backup",db,r.root,quiet=True)
    if image: shutil.copytree(pc,top/"image/pc"); shutil.copy2(db,top/"image/my.brodalf")
    if change: os.environ["BRODALF_NEW_PASSPHRASE"]="the new one"; cli("passphrase",db); os.environ["BRODALF_PASSPHRASE"]="the new one"
    for w in range(2,weeks+1):
        time.sleep(2.6)
        for i in (1,2): (pc/f"docs/o{i}.txt").write_text(f"file {i} week {w}")
        cli("backup",db,r.root,"--scan","--accept-changes",quiet=True)
    if image:
        shutil.move(str(pc),str(top/"pc-before-image")); shutil.move(str(db),str(top/"before-image.brodalf")); shutil.copytree(top/"image/pc",pc); shutil.copy2(top/"image/my.brodalf",db)
        time.sleep(2.6); (pc/"docs/n.txt").write_text("new after the image"); cli("backup",db,r.root,"--scan")
    cli("need",db); shutil.move(str(pc),str(top/"lost-pc")); shutil.move(str(db),str(top/"lost.brodalf")); return top,r
def show(top,out):
    for i in (1,2,3): print(f"o{i}.txt: lost PC {(top/f'lost-pc/docs/o{i}.txt').read_text()!r} restored {(top/out/f'o{i}.txt').read_text()!r}",flush=True)
import re
def oldpass(kind,weeks):
    top,r=base(kind,weeks,True,False); os.environ["BRODALF_PASSPHRASE"]="correct horse"; n=top/"new.brodalf"
    rc,o=cli("recover",r.root,n); m=re.search(r"brodalf-cli recover (\S+\.brodalf) ",o.replace("\r","")); print("the copy it names:",m and m.group(1))
    cli("recover",m.group(1),n); cli("restore",n,top/"r"); show(top,"r"); cli("versions",n,"docs","o1.txt"); window_recover(top,"w-"+kind,"correct horse"); 
    if (top/f"w-{kind}.brodalf").exists(): cli("restore",top/f"w-{kind}.brodalf",top/"rw"); show(top,"rw")
    r.delete()
def image(kind):
    top,r=base(kind,5,False,True); window_recover(top,"w-"+kind,"correct horse"); w=top/f"w-{kind}.brodalf"
    if w.exists(): cli("restore",w,top/"rw"); show(top,"rw")
    r.delete()
step("oldpass-hide",oldpass,"oldhide",5); step("oldpass-enc 11",oldpass,"oldenc",11); step("image-hide",image,"imghide")
os.environ.pop("BRODALF_PASSPHRASE",None); os.environ.pop("BRODALF_NEW_PASSPHRASE",None)
def zeros(n):
    rnd=random.Random(n); top=W/f"z{n}"; pc=top/"pc"; make(pc,600,20,20,rnd); db=top/"z.brodalf"; r=Drive(f"Z{n}",fs="exfat",mb=6000); cli("new",db,pc/"docs",pc/"pics",quiet=True); cli("scan",db,quiet=True); cli("target",db,1,quiet=True); cli("drive",db,r.root,"Red",quiet=True)
    p=bg("backup",db,r.root); when(p,r.root,2); kill(p); done(p)
    fs=[f for f in Path(r.root).rglob("*.txt") if f.parent.parent.name=="docs" and f.stat().st_size>5000]; fs.sort(key=lambda f:f.stat().st_ctime); bad=fs[-3:]; print("there:",len(fs),"spoilt:",[f.name for f in bad])
    for f in bad:
        s=f.stat(); 
        with open(f,"r+b") as h: h.seek(4096); h.write(b"\0"*(s.st_size-4096))
        os.utime(f,ns=(s.st_atime_ns,s.st_mtime_ns))
    cli("backup",db,r.root,"--scan"); cli("need",db); held("after the second backup",pc,r.root); cli("verify",db,r.root,"--unread"); r.delete()
step("zeros1",zeros,1); step("zeros2",zeros,2)
