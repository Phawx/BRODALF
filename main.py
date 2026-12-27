from story import *
def old(n):
    rnd=random.Random(n); top=W/f"o{n}"; pc=top/"pc"; make(pc,60,3,2,rnd); db=top/"o.brodalf"; r=Drive(f"Red{n}",fs="ntfs",mb=2500)
    cli("new",db,pc/"docs",pc/"pics",quiet=True); cli("scan",db,quiet=True); cli("target",db,1,quiet=True); cli("drive",db,r.root,"Red",quiet=True); cli("backup",db,r.root,quiet=True)
    r.unplug(); image=r.vhd.with_name(r.vhd.name.replace(".vhdx","-image.vhdx")); shutil.copy2(r.vhd,image); r.plug()
    for i in range(5): (pc/f"docs/later{i}.txt").write_text(f"later {i}")
    cli("backup",db,r.root,"--scan",quiet=True); cli("need",db); r.unplug()
    newest=r.vhd; r.vhd=image; r.plug()   # the drive as its older image has it
    print("on the drive now:",[f"later{i}.txt" for i in range(5) if list(Path(r.root).rglob(f"later{i}.txt"))])
    a=App(db,wait=7); a.shot(f"o{n}-1-open"); print("\n".join(l[:1500] for l in a.texts().split("\n") if any(x in l for x in("id=125","id=102","id=160"))))
    for d in a.dialogs(): print(a.texts(d)[:1500])
    (pc/"docs/today.txt").write_text("today"); a.keys("{F5}"); time.sleep(4)
    step("menu",a.menu,"Tools->Back up to every plugged-in drive"); time.sleep(5); a.shot(f"o{n}-2-after-backup")
    for d in a.dialogs(): print(a.texts(d)[:1500])
    print("\n".join(l[:2500] for l in a.texts().split("\n") if any(x in l for x in("id=125","id=102","id=160"))))
    a.p.kill(); time.sleep(1)
    (pc/"docs/tomorrow.txt").write_text("tomorrow"); cli("backup",db,"--plugged","--scan"); cli("backup",db,"--plugged","--scan"); cli("need",db)
    print("on the drive now:",[f"later{i}.txt" for i in range(5) if list(Path(r.root).rglob(f"later{i}.txt"))]); r.delete()
step("old1",old,1); step("old2",old,2)
