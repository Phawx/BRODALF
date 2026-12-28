from lab import *
import traceback, shutil, hashlib
W=Path("C:/work"); shutil.rmtree(W,ignore_errors=True); W.mkdir()
def step(f):
    print("\n##########", f.__name__, flush=True)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
    sys.stdout.flush()
def wr(p,t): p=Path(p); p.parent.mkdir(parents=True,exist_ok=True); p.write_text(t)
def copies(d): return sorted(str(p)[3:] for p in Path(d.root).rglob("*") if p.is_file() and "\\Home\\" in str(p))
def rob(a,b,*o): print("### copy",a,"->",b,o); subprocess.run(["robocopy",a,b,"/E","/XD","System Volume Information","$RECYCLE.BIN","/NFL","/NDL","/NJH","/NJS","/COPY:DAT",*o],stdout=subprocess.DEVNULL)
def dlgs(app,name):
    app.shot(name)
    for w in app.dialogs():
        try:
            print("DIALOG",repr(w.window_text()),w.class_name())
            for c in app.uia(w).descendants():
                t=c.window_text()
                if t: print("   ",c.element_info.control_type,repr(t))
        except Exception as e: print("  ?",e)
def press(app,text):
    for w in app.dialogs():
        for c in app.uia(w).descendants(control_type="Button"):
            if c.window_text().replace("&","").startswith(text):
                try: c.invoke()
                except Exception: c.click_input()
                time.sleep(2); print("pressed",text); return True
    print("no button",text); return False
def bar(app):
    print("--- main window texts"); 
    for c in app.win.descendants():
        t=c.window_text()
        if c.is_visible() and t and len(t)>12: print("  ",c.class_name(),repr(t[:500]))
def base(n):
    h=W/n/"Home"; db=W/n/"my.brodalf"
    for i in range(5): wr(h/f"docs/d{i}.txt",f"doc {i} "*(50+i))
    wr(h/"docs/letter.txt","the only letter")
    cli("new",db,h); cli("scan",db); return h,db
def merged():
    h,db=base("m"); red=Drive("Red",mb=1200); big=Drive("Big",mb=2400)
    cli("drive",db,red.root,"Red"); cli("backup",db,red.root); (h/"docs/letter.txt").unlink(); cli("scan",db); red.unplug()
    cli("drive",db,big.root,"Big"); cli("backup",db,big.root)
    red.plug(); rob(red.root,big.root,"/XC","/XN","/XO"); red.unplug()   # Explorer: Skip these files
    cli("check",db,big.root); cli("need",db); cli("drives",db)
    a=App(db,wait=8); dlgs(a,"m1"); a.close()
    red.plug(); ps(f"Format-Volume -DriveLetter {red.letters[0]} -FileSystem NTFS -NewFileSystemLabel Red -Force -Confirm:$false")
    a=App(db,wait=9); dlgs(a,"m2"); bar(a); a.close()
    cli("need",db); cli("drive",db,red.root,"Red","--wiped","Red","--yes"); cli("backup",db,"--plugged"); cli("deleted",db)
    cli("restore",db,W/"m-out","--deleted"); cli("restore",db,W/"m-out2","--deleted","--drive",big.root)
    print("on Big:",copies(big)); a=App(db,wait=8); dlgs(a,"m3"); bar(a); a.close()
    red.delete(); big.delete()
def reuse():
    h,db=base("r"); red=Drive("Old",mb=1200); big=Drive("New",mb=2400)
    cli("drive",db,red.root,"Red"); cli("backup",db,red.root); (h/"docs/letter.txt").unlink(); cli("scan",db)
    rob(red.root,big.root); red.unplug()
    a=App(db,wait=9); dlgs(a,"r1"); bar(a); a.close()
    cli("check",db,big.root); cli("drives",db); big.unplug(); red.plug()
    ps(f"Format-Volume -DriveLetter {red.letters[0]} -FileSystem NTFS -NewFileSystemLabel Spare -Force -Confirm:$false")
    cli("need",db); cli("drives",db); cli("drive",db,red.root,"Spare")
    a=App(db,wait=9); dlgs(a,"r2"); bar(a)
    press(a,"Set it up"); dlgs(a,"r3"); press(a,"Cancel"); dlgs(a,"r4"); a.close()
    red.delete(); big.delete()
def letters():
    h,db=base("l"); a1=Drive("Red",mb=1200); b1=Drive("Blue",mb=1200)
    cli("drive",db,a1.root,"Red"); cli("drive",db,b1.root,"Blue"); cli("backup",db,a1.root); wr(h/"docs/b.txt","only blue"); cli("backup",db,b1.root,"--scan"); (h/"docs/b.txt").unlink(); cli("scan",db)
    x,y=a1.letters[0],b1.letters[0]
    diskpart([f"select volume {x}",f"remove letter={x}"]); diskpart([f"select volume {y}",f"remove letter={y}",f"assign letter={x}"])
    print("now Blue is at",x,"and Red at no letter"); cli("need",db); cli("drives",db); cli("backup",db,"--plugged","--scan"); cli("deleted",db); cli("restore",db,W/"l-out","--deleted")
    # Red mounted in a folder, no letter
    (W/"mnt").mkdir(); vols=ps("Get-Volume | ? FileSystemLabel -eq 'Red' | % Path").strip().splitlines(); print(vols)
    print(subprocess.run(["mountvol",str(W/"mnt"),vols[0].strip()],capture_output=True,text=True)); cli("need",db); cli("status",db,W/"mnt"); wr(h/"docs/n.txt","new"); cli("backup",db,W/"mnt","--scan"); cli("drives",db); cli("need",db)
    app=App(db,wait=8); dlgs(app,"l1"); bar(app); app.close()
    subprocess.run(["mountvol",str(W/"mnt"),"/D"]); cli("need",db); cli("drives",db); print("in the empty folder:",list((W/"mnt").iterdir()))
for f in (merged,reuse,letters): step(f)
