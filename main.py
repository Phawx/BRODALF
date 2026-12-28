from util import *
S={}
def at(d,l):
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(4)
    ps(f"$n=(Get-DiskImage '{d.vhd}').Number; $p=Get-Partition -DiskNumber $n | ? Type -ne Reserved | select -Last 1; if($p.DriveLetter -ne '{l}'){{ Set-Partition -InputObject $p -NewDriveLetter {l} }}")
    d.letters=[l]; d._wait(True); time.sleep(1)
def back(d):
    diskpart([f'select vdisk file="{d.vhd}"',"attach vdisk"]); time.sleep(4)
    n=ps(f"(Get-Partition -DiskNumber (Get-DiskImage '{d.vhd}').Number | ? DriveLetter).DriveLetter").strip(); d.letters=[n[-1]]; print(d.label,"is at",n)
def clone(r,s):
    subprocess.run(["robocopy",r.root,s.root,"/E","/COPY:DAT","/DCOPY:DAT","/XD","System Volume Information","$RECYCLE.BIN"],capture_output=True,text=True)
def setup():
    mk(8); r=S["red"]=Drive("OLD",mb=1300); S["L"]=r.letters[0]
    cli("new",DB,C/"docs",C/"photos",quiet=True); cli("option",DB,"reserve_mb","64",quiet=True); cli("scan",DB,quiet=True)
    cli("drive",DB,r.root,"Red",quiet=True); cli("backup",DB,r.root,quiet=True)
    s=S["spare"]=Drive("NEWBIG",mb=2600); clone(r,s); s.unplug()
    w(C/"docs/letter.txt","the letter"); w(C/"docs/work/d1.txt","doc 1, second version"); cli("backup",DB,r.root,"--scan",quiet=True)
    os.remove(C/"docs/letter.txt"); w(C/"docs/work/d1.txt","doc 1, the third version"); cli("backup",DB,r.root,"--scan",quiet=True); r.unplug()
def no_check():
    print("== the new drive alone, not checked: a backup from the window"); at(S["spare"],S["L"])
    shutil.copy(DB,C/"before.brodalf")
    a=S["a"]=App(DB,wait=9); see(a,"a1"); press(a,"Not now"); time.sleep(2)
    a.button("Back up"); time.sleep(3); a.keys("{DOWN}{ENTER}"); time.sleep(8); see(a,"a2-backed-up"); main_texts(a)
    for t in ("OK","Close"):
        if a.dialogs(): press(a,t)
    a.close(); time.sleep(1); cli("status",DB)
def check():
    a=S["a"]=App(DB,wait=9); see(a,"b1"); press(a,"Check it now"); time.sleep(9); see(a,"b2-checked")
    press(a,"Back up to Red now") or press(a,"Close"); time.sleep(8); see(a,"b3-backed-up"); main_texts(a)
    for t in ("OK","Close"):
        if a.dialogs(): press(a,t)
    a.shot("b4-main")
    a.menu("View->Deleted files..."); time.sleep(3); see(a,"b5-deleted"); press(a,"Close")
    a.menu("View->Status of every drive..."); time.sleep(3); see(a,"b6-status"); press(a,"Close")
    a.button("2 warnings"); time.sleep(2); a.shot("b7-warnings"); a.button("Local backups") if False else None
    a.button("Drives..."); time.sleep(2); a.keys("{DOWN}{RIGHT}"); time.sleep(1); see(a,"b8-menu"); a.keys("{ENTER}"); time.sleep(3); see(a,"b9-details"); a.keys("{ESC}{ESC}")
    for t in ("Close","Cancel"):
        if a.dialogs(): press(a,t)
    a.close(); time.sleep(1); cli("status",DB); cli("deleted",DB)
def restore_away():
    print("== the window: restore the letter with the old disk away"); a=S["a"]=App(DB,wait=9)
    a.menu("View->Deleted files..."); time.sleep(3); press(a,"Restore all"); time.sleep(4); press(a,"Put it back"); time.sleep(6); see(a,"c1"); main_texts(a)
    for t in ("Close","Cancel"):
        if a.dialogs(): press(a,t)
    a.shot("c2")
    print("== the old disk plugged in beside while the window is open"); back(S["red"]); time.sleep(8); see(a,"d1"); press(a,"Not now"); time.sleep(3); a.shot("d2")
    press(a,"Continue the restore"); time.sleep(8); see(a,"d3"); main_texts(a); print("letter back:",(C/"docs/letter.txt").exists() and (C/"docs/letter.txt").read_text())
    a.p.kill(); time.sleep(1); S["red"].unplug()
def both():
    print("== both plugged in, deleted again"); 
    if (C/"docs/letter.txt").exists(): os.remove(C/"docs/letter.txt")
    back(S["red"]); a=S["a"]=App(DB,wait=10); see(a,"e0"); press(a,"Not now"); time.sleep(3)
    a.menu("View->Deleted files..."); time.sleep(3); see(a,"e1"); press(a,"Restore all"); time.sleep(4); press(a,"Put it back"); time.sleep(7); see(a,"e2"); main_texts(a)
    print("letter back:",(C/"docs/letter.txt").exists() and (C/"docs/letter.txt").read_text()); a.p.kill(); time.sleep(1)
def gone():
    print("== the person no longer has the old disk"); S["red"].unplug(); x=C/"gone.brodalf"; shutil.copy(C/"kept.brodalf",x); a=App(x,wait=9); see(a,"f0")
    try: a.button("2 warnings") 
    except Exception: a.button("1 warning")
    time.sleep(2); a.shot("f1"); press(a,"I no longer have that disk"); time.sleep(2); see(a,"f2"); press(a,"I no longer have it"); time.sleep(5); a.shot("f3"); main_texts(a)
    a.menu("View->Deleted files..."); time.sleep(3); see(a,"f4"); a.p.kill(); time.sleep(1); cli("drives",x); back(S["red"])
def commands():
    e=S["red"].root; cli("drives",DB); cli("restore",DB,"C:/back1","--deleted"); cli("deleted",DB); cli("versions",DB,"docs","letter.txt"); cli("restore-version",DB,"docs","work/d1.txt","2","C:/back2"); cli("restore",DB,"C:/back3","--deleted","--drive",e)
    print(ps("Get-ChildItem -Recurse -File C:\\back1,C:\\back2,C:\\back3 | % { $_.FullName + '  ' + (Get-Content $_.FullName) }"))
    print("== the old drive alone"); S["spare"].unplug(); cli("restore",DB,"C:/back4","--deleted"); cli("drives",DB)
def own():
    print("== the window makes the old disk a drive of its own"); back(S["spare"]); a=S["a"]=App(DB,wait=10); see(a,"e1")
    press(a,"Make the disk at"); time.sleep(8); see(a,"e2"); 
    for t in ("OK","Close"):
        if a.dialogs(): press(a,t)
    main_texts(a); a.close(); time.sleep(1); cli("drives",DB); cli("deleted",DB); cli("need",DB)
def spanish():
    for k in ('red','spare'): S[k].unplug()
    at(S['spare'],S['L'])
    for code in ("de","es"):
        print("== in",code)
        subprocess.run(["reg","add","HKCU\\Software\\BRODALF","/v","Language","/t","REG_SZ","/d",code,"/f"],capture_output=True)
        x=C/f"{code}.brodalf"; shutil.copy(C/"kept.brodalf",x); a=App(x,wait=9); see(a,f"g1-{code}")
        for t in ("Jetzt nicht","Ahora no"):
            if a.dialogs() and press(a,t): break
        for t in ("2 Warn","2 Hinw","2 avisos","2 "):
            try: a.button(t); break
            except Exception: pass
        time.sleep(2); a.shot(f"g2-{code}"); main_texts(a)
        a.keys("{F10}{RIGHT}{ENTER}"); time.sleep(1); a.shot(f"g3-{code}"); a.p.kill(); time.sleep(1)
def keep(): shutil.copy(DB,C/"kept.brodalf")
for f in (setup,no_check,check,keep,restore_away,both,gone,commands,own,spanish): step(f)
