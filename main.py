from story import *
import threading
sys.stderr=sys.stdout
DBP.parent.mkdir(parents=True,exist_ok=True)
for i in range(12): w(f"Documents/doc{i}.txt",f"doc {i} v1\n"*20)
for i in range(6): w(f"Pictures/2024/img{i}.jpg",os.urandom(300000))
w("Documents/Work/thesis.docx",b"thesis v1"*500); w("Documents/Work/budget.xlsx",b"budget v1"*300)
NEWD=["Set it up","Set up drive","Back up now","OK"]
A={}; H={}
def s(): return A["s"]
@step
def first():
    cli("new",DBP,PC/"Documents",PC/"Pictures"); A["s"]=S(); s().settle()
    for n,mb,fs in (("Red",1700,"ntfs"),("Blue",1100,"exfat")):
        A[n]=Drive(n,mb=mb,fs=fs); ALL.append(A[n]); time.sleep(3); s().settle(NEWD)
    drivecheck(ALL,"first"); oracle(s(),"first")
@step
def edit_during_backup():
    """many bigger files; while the backup runs they are edited, renamed, replaced"""
    for i in range(30): w(f"Pictures/2025/big{i}.raw",os.urandom(9_000_000))
    A["Blue"].unplug(); time.sleep(1); scan(s())
    t,e=big(s()); print("big",t); s().app.button(t.replace("&",""))
    for i in range(30):
        try:
            if i%3==0: (PC/f"Pictures/2025/big{i}.raw").write_bytes(os.urandom(9_000_000))
            elif i%3==1: os.rename(PC/f"Pictures/2025/big{i}.raw",PC/f"Documents/moved{i}.raw")
            else:
                f=open(PC/f"Pictures/2025/big{i}.raw","ab"); f.write(b"more"*1000); f.close()
        except OSError as e: print("  (busy)",i,e)
        time.sleep(.05)
    s().settle(); s().shot("during"); drivecheck(ALL,"during"); s().say("during"); oracle(s(),"during")
    scan(s()); untilgreen(s(),"during-green")
    A["Blue"].plug(); time.sleep(3); s().settle(); untilgreen(s(),"during-blue")
@step
def locked_file():
    """open in another program that shares it with nobody, after an edit"""
    p=PC/"Documents/mail.pst"; w("Documents/mail.pst",b"mail 1"*9999); scan(s()); untilgreen(s(),"pst")
    w("Documents/mail.pst",b"mail 2"*9999)
    import win32file,win32con
    h=win32file.CreateFile(str(p),win32con.GENERIC_READ|win32con.GENERIC_WRITE,0,None,win32con.OPEN_EXISTING,0,None)
    scan(s()); s().shot("locked"); crop(s(),"locked"); pressbig(s()); print(cli("need",DBP)[1]); crop(s(),"locked-after-big"); s().shot("locked2")
    h.Close(); scan(s()); untilgreen(s(),"unlocked")
@step
def moved_replaced_older():
    d=PC/"Documents"; q=PC/"Pictures"
    old=(d/"Work/thesis.docx").read_bytes(); st=os.stat(d/"Work/thesis.docx")
    w("Documents/Work/thesis.docx",b"thesis v2"*500); w("Documents/Work/budget.xlsx",b"budget v2"*300); scan(s()); untilgreen(s(),"v2")
    w("Documents/Work/thesis.docx",old,st.st_mtime)                       # older one put back, same size, old date
    os.rename(d/"doc1.txt",d/"x"); os.rename(d/"doc2.txt",d/"doc1.txt"); os.rename(d/"x",d/"doc2.txt")   # swapped, same size
    os.replace(d/"doc5.txt",q/"doc5.txt"); os.replace(d/"doc6.txt",d/"doc7.txt")
    os.rename(q/"2024",d/"Trip 2024"); shutil.copy2(d/"doc8.txt",q/"doc8.txt")
    b=(d/"doc9.txt").read_bytes(); t=os.stat(d/"doc9.txt").st_mtime; w("Documents/doc9.txt",b.replace(b"v1",b"vX"),t)   # same size and date
    scan(s()); s().shot("moved"); oracle(s(),"moved"); untilgreen(s(),"moved-green")
@step
def delete_weeks():
    d=PC/"Documents"; H["del"]={k:v for k,v in tree(d/"Trip 2024").items()}; shutil.rmtree(d/"Trip 2024"); (d/"doc10.txt").unlink()
    scan(s()); s().shot("deleted"); 
    for i in range(3): w("Documents/diary.txt",f"day {i}"*50); scan(s()); untilgreen(s(),f"day{i}")
    s().app.menu("View->Deleted files..."); time.sleep(1.5); s().shot("deleted-list")
    for x in s().app.dialogs(): print(uiatexts(x.handle)[0][:40],[b.window_text() for b in uiatexts(x.handle)[1]])
    s().app.button("Restore all",[x for x in s().app.dialogs() if "eleted" in x.window_text()][0]); time.sleep(2); s().shot("restore-all")
    for x in s().app.dialogs(): print(uiatexts(x.handle)[0][:30],[b.window_text() for b in uiatexts(x.handle)[1]][:12])
    from pywinauto.keyboard import send_keys
    out=TMP/"got-back"; out.mkdir(exist_ok=True); send_keys(str(out)); time.sleep(.5); send_keys("{ENTER}"); time.sleep(1.5)
    for x in s().app.dialogs():
        for c in uiatexts(x.handle)[1]:
            if c.window_text()=="Select Folder": c.click_input(); break
    time.sleep(1.5); s().shot("restore-go"); s().settle(["Restore"]); s().shot("restored"); g=set(tree(out).values()); print("BACK THROUGH THE WINDOW:",sum(v in g for v in H["del"].values()),"of",len(H["del"]),list(tree(out))[:12])
@step
def reformat_red():
    r=A["Red"]; before=dict(Dold["Red"])
    print(ps(f"Format-Volume -DriveLetter {r.letters[0]} -FileSystem NTFS -NewFileSystemLabel 'Red' -Force -Confirm:$false"))
    Dold["Red"]={}; time.sleep(3); s().app.win.set_focus(); time.sleep(2); s().shot("reformat"); s().settle(); s().shot("reformat2"); s().say("reformat"); oracle(s(),"reformat")
    pressbig(s()); oracle(s(),"reformat-big"); r.unplug(); time.sleep(2); r.plug(); time.sleep(3); s().settle(); s().shot("replug"); drivecheck(ALL,"replug"); untilgreen(s(),"reformat-green")
@step
def unplug_mid():
    for i in range(25): w(f"Documents/video/v{i}.mp4",os.urandom(12_000_000))
    scan(s()); t,e=big(s()); s().app.button(t.replace("&","")); time.sleep(.8); who="Red" if "Red" in t else "Blue"; print("pull",who,"during",t); A[who].unplug(); time.sleep(2); s().shot("pulled"); s().settle(); s().say("pulled"); oracle(s(),"pulled")
    A[who].plug(); time.sleep(3); s().settle(); drivecheck(ALL,"pulled"); s().shot("back"); untilgreen(s(),"pulled-green"); s().shot("green")
@step
def the_end():
    s().app.close()
    for d in ALL:
        cli("check",DBP,d.root)
    for one in ALL:
        for d in ALL:
            if d is not one: d.unplug()
        for args,t in ((["restore",DBP,TMP/f"all-{one.label}"],PC),):
            cli(*args)
            a=tree(PC); b={k:v for k,v in tree(TMP/f"all-{one.label}").items()}
            print("only from",one.label,"missing or different:",[k for k in a if b.get(k)!=a[k]][:20],"extra",[k for k in b if k not in a][:10])
        cli("restore",DBP,TMP/f"del-{one.label}","--deleted"); g=set(tree(TMP/f"del-{one.label}").values()); print("deleted trip back:",sum(v in g for v in H["del"].values()),"of",len(H["del"]))
        cli("recover",one.root,TMP/f"rec-{one.label}.brodalf"); 
        for d in ALL:
            if d is not one: d.plug()
runall()
