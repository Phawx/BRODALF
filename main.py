from kit import *
import threading
files(60,14)   # about 450 MB
os.makedirs(W+r"\out")
R=Drive("Red",mb=1800); B=Drive("Blue",mb=1800)
cli("new",DB,W+r"\Documents",W+r"\Photos",quiet=True); cli("scan",DB,quiet=True)
cli("drive",DB,R.root,"Red","--location","Box 1",quiet=True); cli("drive",DB,B.root,"Blue","--location","Box 2",quiet=True)
S={**{"Documents\\"+k:v for k,v in tree(W+r"\Documents").items()},**{"Photos\\"+k:v for k,v in tree(W+r"\Photos").items()}}
a=A(DB); a.maxi(); a.idle()
def copies(d):
    r={}
    for b,_,fs in os.walk(d.root+"BRODALF"):
        for f in fs: r[os.path.join(b,f)[len(d.root):]]=os.path.getsize(os.path.join(b,f))
    return r
def pull_backup():
    a.menu("Tools->Back up to every plugged-in drive"); 
    time.sleep(.4); print("log at pull",a.log(3)); B.unplug(); a.idle(); a.see("a-pull",14); a.clear()
def replug():
    B.plug(); time.sleep(3); a.see("b-replug",6); a.clear(); print([k for k in copies(B) if "tmp" in k]); a.menu("Tools->Back up to every plugged-in drive"); a.idle(); a.see("b-backup",10); a.clear(); print([k for k in copies(B) if "tmp" in k]); print(len(copies(B)),len(copies(R)))
def pull_check():
    a.cmd(109); a.see("c-menu"); a.keys("{DOWN}{ENTER}"); a.see("c-check"); 
    a.press("Check every",quiet=False,wait=.2); time.sleep(.3); R.unplug() ; a.idle(); a.see("c-pulled",10); a.clear(); print("letters",R.root,B.root); 
    if not os.path.exists(R.root): R.plug(); time.sleep(3)
    a.see("c-replugged"); a.clear(); cli("drives",DB)
def pull_restore():
    os.makedirs(W+r"\out\all"); a.tab(6); a.button("Restore everything"); a.folder(W+r"\out\all"); time.sleep(.2); a.see("d-ask")
    print(a.alltext(271)); 
    a.press("Restore",quiet=True,wait=.1); time.sleep(.2); R.unplug(); a.idle(); a.see("d-pulled",10); a.clear()
    cmp(S,W+r"\out\all","src","out"); R.plug(); time.sleep(3); a.tab(6); a.see("d-replugged"); a.button("Continue the restore"); a.idle(); a.see("d-cont",10); a.clear(); cmp(S,W+r"\out\all","src","out")
def killb():
    global a
    for i in range(6): put(rf"{W}\Photos\more\m{i}.mp4",os.urandom(1<<20)*40)
    S.update({"Photos\\"+k:v for k,v in tree(W+r"\Photos").items()})
    a.menu("Tools->Scan the backup roots for changes now"); a.idle(); a.menu("Tools->Back up to every plugged-in drive"); time.sleep(.5); a.kill(); print("killed")
    print([k for d in(R,B) for k in copies(d) if "tmp" in k]); print(os.listdir(W)); a=A(DB); a.maxi(); a.idle(); a.see("e-reopen",14); a.clear(); a.menu("Tools->Back up to every plugged-in drive"); a.idle(); a.see("e-back",10); a.clear(); print([k for d in(R,B) for k in copies(d) if "tmp" in k])
def damage():
    ps_=[os.path.join(b,f) for b,_,fs in os.walk(R.root+"BRODALF") for f in fs if f in("doc 003.txt","IMG_0004.jpg","clip02.mp4")]
    for p in ps_:
        st=os.stat(p); 
        with open(p,"r+b") as f: f.seek(700); f.write(b"\0BAD\0")
        os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns)); print("damaged",p)
    a.cmd(109); a.keys("{UP}"); a.see("f-menu"); a.keys("{ESC}{ESC}"); a.clear()
    a.tab(3); a.see("f-local"); a.row(270 if False else a_list(),"Red"); a.button("Check"); a.see("f-ask"); a.press("Check every"); a.idle(); a.see("f-checked",12); a.clear()
    a.tab(1); a.see("f-files"); a.menu("Tools->Back up to every plugged-in drive"); a.idle(); a.see("f-repaired",12); a.clear(); print([k for k in copies(R) if "damaged" in k]); cli("check",DB,R.root)
def a_list():
    for c in a.win.descendants(class_name="SysListView32"):
        if c.is_visible(): print("visible list",c.control_id(),c.item_count()); return c.control_id()
def lostdb():
    global a
    a.kill(); os.rename(DB,W+r"\hidden.old"); 
    shutil.move(W+r"\Documents",W+r"\Dokumente")
    a=A(); a.maxi(); a.see("g-nodb"); a.clear(); a.cmd(0) ; a.win.menu_select("File->Recover the database from a backup drive..."); time.sleep(3); a.see("g-rec"); a.press("Recover"); a.press("Use",quiet=True); a.see("g-rec2")
    a.folder(W+r"\recovered.brodalf"); a.see("g-rec3"); a.idle(); a.see("g-rec4",20); a.clear()
    os.makedirs(W+r"\out\rec",exist_ok=True); a.tab(6); a.button("Restore everything"); a.flow("g-restore","@"+W+r"\out\rec"); a.clear(); cmp(S,W+r"\out\rec","src","rec")
for f in(pull_backup,replug,pull_check,pull_restore,killb,damage,lostdb): 
    step(f); 
    try: a.clear()
    except Exception as e: print(e)
a.kill()
