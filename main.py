from story import *
sys.stderr=sys.stdout
DBP.parent.mkdir(parents=True,exist_ok=True)
for i in range(12): w(f"Documents/doc{i}.txt",f"doc {i} v1\n"*20)
for i in range(6): w(f"Pictures/2024/img{i}.jpg",os.urandom(300000))
for i in range(4): w(f"Music/song{i}.mp3",os.urandom(100000))
w("Documents/Work/thesis.docx",b"thesis v1"*500); w("Documents/Work/budget.xlsx",b"budget v1"*300); w("Documents/Secret/tax.pdf",b"tax v1"*300)
NEWD=["Set it up","Set up drive","Back up now","OK"]
A={}; ENC=set()
def s(): return A["s"]
def typ(t): s().app.keys(t)
def pick(folder):
    """a folder dialog: type the path"""
    time.sleep(2); s().shot("picker"); typ("%d") if False else None
    from pywinauto.keyboard import send_keys
    send_keys(str(folder).replace("/","\\"),with_spaces=True); time.sleep(.5); send_keys("{ENTER}"); time.sleep(2)
    for x in s().app.dialogs():
        t,b=uiatexts(x.handle)
        for c in b:
            if c.window_text() in("Select Folder",): c.click_input(); time.sleep(1.5); return
def fresh(pcn=None): s().app.close(); time.sleep(1); A["s"]=S(); s().settle()
@step
def first():
    cli("new",DBP,PC/"Documents",PC/"Pictures"); A["s"]=S(); s().settle()
    for n,mb,fs in (("Red",1700,"ntfs"),("Blue",1100,"exfat")):
        A[n]=Drive(n,mb=mb,fs=fs); ALL.append(A[n]); time.sleep(3); s().settle(NEWD)
    drivecheck(ALL,"first"); oracle(s(),"first")
@step
def above():
    s().app.close(); cli("add",DBP,PC,"--take-in"); A["s"]=S(); s().settle(); untilgreen(s(),"above")
@step
def swap_letters():
    r,b=A["Red"],A["Blue"]; lr,lb=r.letters[0],b.letters[0]
    r.unplug(); time.sleep(1)
    print(ps(f"Get-Partition -DriveLetter {lb} | Set-Partition -NewDriveLetter {lr}")); b.letters=[lr]; time.sleep(3); s().settle(); s().shot("swap1"); drivecheck([b],"swap")
    diskpart([f'select vdisk file="{r.vhd}"',"attach vdisk"]); time.sleep(3)
    print(ps("Get-Volume | ft DriveLetter,FileSystemLabel,Size")); 
    r.letters=[lb]
    if not os.path.exists(r.root): print(ps(f"$v=Get-Volume -FileSystemLabel Red; $v|Get-Partition|Set-Partition -NewDriveLetter {lb}"))
    time.sleep(3); s().settle(); s().shot("swap2"); drivecheck(ALL,"swap"); w("Documents/doc7.txt","after swap"); scan(s()); untilgreen(s(),"swap")
    ps(f"Set-Volume -DriveLetter {r.letters[0]} -NewFileSystemLabel Holiday"); fresh(); s().shot("relabel"); oracle(s(),"relabel")
@step
def other_pc():
    """Red goes to work: the database is recovered there, files restored, edited, backed up; comes home"""
    w("Documents/home-only.txt","at home 1"); scan(s()); untilgreen(s(),"before-away"); s().app.close()
    home=PC.with_name("pc-home"); os.rename(PC,home); PC.mkdir()
    o=Path("C:/work/f.brodalf"); o.parent.mkdir(exist_ok=True); e={"LOCALAPPDATA":"C:\\work\\la","BRODALF_PASSPHRASE":"pass word 1"}
    r=A["Red"]; A["Blue"].unplug()
    cli("recover",r.root,o,env=e); cli("restore",o,PC,env=e); cli("scan",o,env=e)
    w("Documents/Work/thesis.docx",b"thesis at work"*400); w("Documents/work-new.txt","made at work"); (PC/"Documents/doc3.txt").unlink(); os.rename(PC/"Documents/doc4.txt",PC/"Documents/doc4-renamed.txt"); w("Documents/doc6.txt","both: work")
    cli("backup",o,r.root,"--scan",env=e); drivecheck([r],"work"); worktree=tree(PC)
    os.rename(PC,PC.with_name("pc-work")); os.rename(home,PC); w("Documents/doc6.txt","both: home"); w("Documents/home2.txt","home 2"); r.unplug()
    A["Blue"].plug(); A["s"]=S(); s().settle(); untilgreen(s(),"home-blue"); r.plug(); time.sleep(4); before=tree(PC); s().shot("came-home"); s().settle(["Bring in","Bring them","Put","Check every copy"]); s().shot("brought"); s().say("brought"); oracle(s(),"brought")
    for i in range(3): pressbig(s(),["Bring","Put","OK"]); s().shot(f"home-big{i}"); drivecheck(ALL,"home")
    scan(s()); untilgreen(s(),"home-end"); a=tree(PC); held=set().union(*[set(t.values()) for t in Dold.values()])
    print("changed at home:",{k:(a.get(k) or "gone")[:8] for k in before if a.get(k)!=before[k]},"new:",[k for k in a if k not in before])
    for k,h in before.items():
        if h not in a.values() and h not in held: print("!!! LOST CONTENT",k)
    for k,h in worktree.items():
        if h not in a.values() and h not in held: print("!!! LOST WORK CONTENT",k)
    A["exp"]=a
@step
def moved_root():
    s().app.close(); os.rename(PC,PC.with_name("My files")); A["s"]=S(); s().shot("rootgone"); s().say("rootgone"); s().settle(["Later","Not now","Cancel"]); s().shot("rootgone2"); cli("need",DBP); s().app.close(); os.rename(PC.with_name("My files"),PC); A["s"]=S(); s().settle(); oracle(s(),"rootback")
@step
def monkey():
    """two weeks of random work with the big button only"""
    R=random.Random(7); n=0; t0=time.time(); sticky={}
    while time.time()-t0<330:
        n+=1; fs=[k for k in tree(PC)]
        for _ in range(R.choice([1,2,4])):
            k=R.random(); f=R.choice(fs); p=PC/f
            if not p.exists(): continue
            if k<.35: w(f,f"edit {n} {R.random()}"*30); print("  edit",f)
            elif k<.55: q=p.with_name(f"r{n}{R.randrange(99)}{p.suffix}"); os.rename(p,q); print("  rename",f,q.name)
            elif k<.65: p.unlink(); print("  delete",f)
            elif k<.75: q=PC/R.choice(["Documents","Pictures","Music","Neu/Tief"])/p.name; q.parent.mkdir(parents=True,exist_ok=True); os.replace(p,q); print("  move",f,q)
            elif k<.85: q=PC/R.choice(fs); q.exists() and q!=p and (os.replace(p,q),print("  over",f,q))
            elif k<.9 and p.stem.lower()!=p.stem.upper(): q=p.with_name(p.stem.swapcase()+p.suffix); os.rename(p,q); print("  case",f,q.name)
            else: w(f"Neu/n{n}{R.randrange(99)}.txt",f"new {n} {R.random()}"); print("  new")
        for d in ALL:
            if R.random()<.35:
                (d.unplug if os.path.exists(d.root) else d.plug)(); print("  toggled",d.label,os.path.exists(d.root)); time.sleep(2)
        s().settle(); scan(s())
        for i in range(2): pressbig(s(),["Check every copy"])
        drivecheck(ALL,"monkey")
        if n%3==0: oracle(s(),f"monkey{n}")
    for d in ALL:
        if not os.path.exists(d.root): d.plug(); time.sleep(2)
    s().settle(); scan(s()); untilgreen(s(),"monkey-end",["Check every copy"])
@step
def disaster():
    s().app.close(); keep=PC.with_name("pc-gone"); a=tree(PC); os.rename(PC,keep); PC.mkdir(); DBP.rename(DBP.with_name("old.brodalf"))
    e={"BRODALF_PASSPHRASE":"pass word 1"}
    for one in ALL:
        for d in ALL:
            if d is not one: d.unplug()
        n=TMP/f"rec-{one.label}.brodalf"; cli("recover",one.root,n,env=e); cli("restore",n,TMP/f"all-{one.label}",env=e); b=tree(TMP/f"all-{one.label}")
        print("ONLY FROM",one.label,"missing or different:",[k for k in a if b.get(k)!=a[k]][:20],"extra",[k for k in b if k not in a][:10])
        for d in ALL:
            if d is not one: d.plug()
runall()
