from w import *
DB=H/"my.brodalf"; roots=[DOC,PIC]; a=None
def big():
    for c in a.win.descendants(class_name="Button"):
        if c.control_id()==125 and c.is_visible(): print("BIG BUTTON:",c.window_text(),c.is_enabled()); c.click(); time.sleep(1); return
def show(t): a.snap(t,0); a.head()
def warn():
    for c in a.win.descendants(class_name="Button"):
        if "warning" in c.window_text() and c.is_visible(): c.click(); time.sleep(1); break
@step("PC switched off in a backup (process killed, disk detached)")
def _():
    global R,a
    mk(3,150,60)
    for i in range(150): 
        p=PIC/f"Phone/B{i}.jpg"; p.parent.mkdir(exist_ok=True); p.write_bytes(b"\xff\xd8\xff\xe0"+random.randbytes(3000000))
    cli("new",DB,DOC,PIC,quiet=True); R=Drive("Red",fs="exfat",mb=1700); cli("drive",DB,R.root,"Red",quiet=True)
    for n,dl in enumerate((1.6,0.9)):
        a=A(DB); a.drain((),tag="o",quiet=2); big(); time.sleep(dl); a.p.kill(); a.p.wait(); R.unplug(); time.sleep(1); R.plug(); time.sleep(2); print("on Red after kill, missing:",len(holds(R.root,roots)))
        (DOC/"Letters/doc 005.txt").write_text(f"changed after crash {n}\n"*30)
    a=A(DB); a.drain(("OK","Close"),tag="after-kill",quiet=4); warn(); show("after-kill"); cli("need",DB) if False else None
    big(); a.drain(("Back up","OK","Close"),tag="again",quiet=5); show("again"); check([R],roots); print("tmp",[x for x in tree(R.root) if x.endswith("-tmp")][:5]); a.close(); cli("check",DB,"Red"); cli("restore",DB,"C:\\o1"); same(DOC,"C:/o1/Documents"); same(PIC,"C:/o1/Pictures"); R.unplug()
@step("FAT32 stick and a film over 4 GB; write-protected drive")
def _():
    global a
    q=Path("C:/films"); q.mkdir(); (q/"short.mp4").write_bytes(random.randbytes(500000)); 
    with open(q/"long.mp4","wb") as f:
        b=random.randbytes(1<<20)
        for i in range(4200): f.write(i.to_bytes(8,"big")+b[8:])
    d2=H/"films.brodalf"; cli("new",d2,q,quiet=True); F=Drive("Stick",fs="fat32",mb=6500); a=A(d2); a.drain((),tag="f0",quiet=3); 
    F.unplug(); F.plug(); time.sleep(3); a.drain(("Set it up as a backup drive","No, set it up as a new drive","Set up drive","Back up now","OK","Close"),tag="fat",quiet=6); warn(); show("fat"); big(); a.drain(("OK","Close"),tag="fat2",quiet=4); a.close(); cli("need",d2)
@step("write-protected")
def _():
    diskpart([f'select vdisk file="{R.vhd}"','attach vdisk readonly']); time.sleep(3); (DOC/"Letters/doc 010.txt").write_text("x"*50); global a
    a=A(DB); a.drain((),tag="ro",quiet=3); big(); a.drain(("OK","Close"),tag="ro2",quiet=5); warn(); show("ro"); a.close(); cli("restore",DB,"C:\\o3","--path","Documents/Letters"); print(len(tree("C:/o3")))
