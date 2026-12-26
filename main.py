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
def add_above():
    s().app.button("Add backup root"); pick(PC); s().shot("above"); s().settle(["Add","Take","Make","Yes","OK"]); s().shot("above2"); s().say("above"); scan(s()); untilgreen(s(),"above")
@step
def leave_out():
    s().app.button("What to leave out"); time.sleep(1.5); s().shot("leaveout"); 
    for x in s().app.dialogs(): print(s().app.texts(x))
    typ("^{END}{ENTER}Music/{ENTER}"); s().shot("leaveout2"); s().settle(["OK","Save"]); scan(s()); s().shot("leftout"); s().say("leftout"); oracle(s(),"leftout")
    w("Music/new.mp3",os.urandom(50000)); cli("skip",DBP); s().app.close(); cli("skip",DBP,"--reset"); [cli("skip",DBP,"--root",r,"--reset") for r in ("pc",)]; A["s"]=S(); s().settle(); untilgreen(s(),"backin")
@step
def settings_copies():
    for n in ("3","1","2"):
        s().app.button("Settings"); time.sleep(1.2)
        d=[x for x in s().app.dialogs()][0]
        e=[c for c in d.descendants() if c.control_id()==1125][0]; e.set_edit_text(n) if hasattr(e,"set_edit_text") else e.set_window_text(n); time.sleep(.5); s().shot("settings"+n); s().settle(["OK"]); oracle(s(),"copies"+n)
@step
def encrypt():
    cli("encrypted-folders",DBP); s().app.close(); e={"BRODALF_NEW_PASSPHRASE":"pass word 1","BRODALF_PASSPHRASE":"pass word 1"}
    cli("encrypt-folder",DBP,"pc","Documents/Secret",env=e); A["s"]=S(); s().settle()
    w("Documents/Secret/tax.pdf",b"tax v2"*300); w("Documents/Secret/new.pdf",b"new"*300); shutil.move(PC/"Documents/doc2.txt",PC/"Documents/Secret/doc2.txt")
    scan(s()); s().shot("enc"); t,b=big(s()); print("big",t); s().app.button(t.replace("&","")); time.sleep(1.5); s().shot("askpass")
    for x in s().app.dialogs(): print(uiatexts(x.handle)[0])
    typ("pass word 1{ENTER}"); s().settle(); s().shot("enc2"); s().say("enc"); drivecheck(ALL,"enc"); untilgreen(s(),"enc")
    print([k for k in Dold["Red"] if k.endswith(".bdenc")],[k for k in Dold["Blue"] if k.endswith(".bdenc")])
    s().app.close(); cli("plain-folder",DBP,"pc","Documents/Secret",env=e); A["s"]=S(); s().settle(); w("Documents/Secret/tax.pdf",b"tax v3"*300); scan(s()); untilgreen(s(),"plain")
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
    A["Blue"].plug(); A["s"]=S(); s().settle(); untilgreen(s(),"home-blue"); r.plug(); time.sleep(4); before=tree(PC); s().shot("came-home"); s().settle(["Bring in","Bring them","Put"]); s().shot("brought"); s().say("brought"); oracle(s(),"brought")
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
