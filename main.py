from gui import *
P=r"C:\Users\Public\home"; DOC=P+r"\Documents"; PIC=P+r"\Pictures"; DB=r"C:\Users\Public\family.brodalf"
R=random.Random(7); ser=[0]
def w(p,n=None):
    ser[0]+=1; os.makedirs(os.path.dirname(p),exist_ok=True); open(p,"wb").write(f"{p} {ser[0]} ".encode()+R.randbytes(n if n is not None else R.choice([50,3000,60000,400000])))
for i in range(80): w(DOC+rf"\Letters {i%4}\letter {i}.txt")
for i in range(60): w(PIC+rf"\{2024+i%2}\IMG {i}.jpg")
drives={}; old={}; lost=set()
def truth(tag,fresh=True):
    """with the app closed: what it says of each file against the bytes"""
    pc={}
    for r in (DOC,PIC): pc.update({(r,k.replace("\\","/")):v for k,v in tree(r).items()})
    for n,d in drives.items():
        if os.path.exists(d.root):
            t={k:v for k,v in tree(d.root+"BRODALF").items() if not k.endswith(".brodalf-tmp")}
            for k,v in old.get(n,{}).items():
                if t.get(k)!=v: print(f"!!! {tag}: {n}: {k} gone or rewritten")
            old[n]=t
    f=r"C:\Users\Public\l.csv"; c,o=cli("export",DB,f,"--replace","--yes",quiet=True)
    if c: print("!!! export",o); return
    rows=list(csv.reader(io.StringIO(open(f,encoding="utf-8-sig").read())))[1:]; seen=0; short=0; ok=0; miss=[]
    for fo,fi,sz,mod,dele,nv,on,cnt in rows:
        if dele!="no": continue
        seen+=1; h=pc.get((fo,fi.replace("\\","/"))); short+=int(cnt)<2
        if h is None: miss.append(fi); continue
        for n in [x.strip() for x in on.replace(";",",").split(",") if x.strip()]:
            if "(" in n: continue
            ok+=1
            if n in lost: print("!!! counted on lost",n)
            if h not in old.get(n,{}).values(): print(f"!!! {tag}: SAYS SAFE, IS NOT: {fo} {fi} on {n}")
    print(f"TRUTH {tag}: {len(pc)} files on the PC, {seen} listed, {short} short of 2, {ok} claims looked at; listed but not here: {len(miss)} {miss[:3]}"); cli("need",DB)
    return pc
def restart(tag,answers=()):
    openapp(DB,2); step(tag,None,answers)
def close():
    S["a"].close(); print("exit",S["a"].p.poll())
# --- first backup, by the README
openapp(); step("start")
def new():
    a=S["a"]; a.button("New database"); 
    for p in (DOC,PIC):
        x=[q for q in a.dialogs() if "what to back up" in q.window_text()][0]; press(x,"Add a folder"); time.sleep(1.5); pick(p)
    shot("new-list"); x=[q for q in a.dialogs() if "what to back up" in q.window_text()][0]; press(x,"Next"); time.sleep(2); shot("new-save"); a.keys(DB+"{ENTER}"); time.sleep(3)
step("newdb",new,texts=True)
if not os.path.exists(DB): print("!!! the window made no database, using the command line"); close(); cli("new",DB,DOC,PIC); restart("open")
SETUP=[("Give the drive a name","Set up drive"),("Set it up as a backup drive","Set it up as a backup drive"),("","Back up now"),("","OK"),("","Set it up"),("","Not now")]
drives["Red"]=Drive("Red",mb=3000); step("plug-red",None,SETUP,90); 
try: S["a"].button("Eject")
except Exception as e: print("eject:",e)
step("eject-red"); print("still there:",os.path.exists(drives["Red"].root)); 
if os.path.exists(drives["Red"].root): drives["Red"].unplug()
drives["Blue"]=Drive("Blue",fs="exfat",mb=3000); step("plug-blue",None,SETUP,90,texts=True); drives["Blue"].unplug(); step("both-away"); close(); 
for n in drives: drives[n].plug()
truth("first backups"); drives["Blue"].unplug()
# --- weeks: edits, renames, moves, deletions; app open
restart("open2")
for i in range(12): w(DOC+rf"\Letters 1\letter {4*i+1}.txt")
os.rename(PIC+r"\2024",PIC+r"\2024 Summer"); shutil.move(DOC+r"\Letters 2\letter 2.txt",PIC+r"\moved letter.txt"); os.remove(DOC+r"\Letters 3\letter 3.txt"); w(DOC+r"\new.docx")
step("scan-after-edits",lambda:S["a"].button("Scan now")); step("backup-red",lambda:(S["a"].keys("^b"),time.sleep(1),shot("backup-menu"),S["a"].keys("{DOWN}{ENTER}")),[("","Back up")]); close(); truth("second backup to Red")
# --- pulled out in the middle of a backup
for i in range(50): w(PIC+rf"\big\VID {i}.mov",25_000_000 if i<40 else 9000)
restart("open3"); 
def wait_job(s=6):
    e=time.time()+s
    while time.time()<e:
        if job(): time.sleep(.8); return
        time.sleep(.05)
def yank():
    S["a"].keys("^b"); time.sleep(.7); S["a"].keys("{DOWN}{ENTER}"); wait_job(); shot("mid-backup"); print("job runs:",job()); drives["Red"].unplug()
step("yank-red",yank,[("","Close"),("","OK")],texts=True)
drives["Red"].plug(); step("red-back",None,[("","Not now"),("","Close")]); close(); truth("Red pulled out mid-backup")
# --- the app killed in the middle
drives["Red"].unplug(); drives["Blue"].plug(); restart("open4"); S["a"].keys("^b"); time.sleep(.7); S["a"].keys("{DOWN}{ENTER}"); wait_job(); shot("mid-backup-blue"); print("job runs:",job()); S["a"].p.kill(); time.sleep(1); truth("killed mid-backup to Blue")
# --- closed in the middle, by the X
restart("open5"); 
def x(): S["a"].keys("^b"); time.sleep(.7); S["a"].keys("{DOWN}{ENTER}"); wait_job(); print("job runs:",job()); S["a"].win.post_message(0x10)
step("close-mid-job",x,[("","Stop"),("","Close"),("","Yes")]); 
if S["a"].alive(): close()
truth("closed mid-backup to Blue")
restart("open6"); step("backup-blue",lambda:(S["a"].keys("^b"),time.sleep(1),S["a"].keys("{DOWN}{ENTER}")),[("","Back up")],120); close(); truth("Blue finished")
# --- another letter
drives["Red"].plug(); L=drives["Red"].d if hasattr(drives["Red"],"d") else drives["Red"]; print(ps(f"Set-Partition -DriveLetter {L.letters[0]} -NewDriveLetter M")); L.letters[0]="M"; time.sleep(2)
restart("open7"); step("backup-both",lambda:S["a"].menu("Tools->Back up to every plugged-in drive"),[("","Back up")],150,texts=True); close(); pc=truth("both, Red under M:")
# --- restore: a file, a folder, everything into a new folder; in place
restart("open8")
def rest(dest): 
    def f(): S["a"].button("Restore everything"); time.sleep(1.5); os.makedirs(dest,exist_ok=True); pick(dest)
    return f
ANS=[("","Restore"),("","OK"),("","Yes"),("","Close")]
step("restore-tab",lambda:S["a"].keys("^6")); step("restore-all",rest(r"C:\Users\Public\back"),ANS,150)
g=tree(r"C:\Users\Public\back"); e={("Documents\\" if r==DOC else "Pictures\\")+k.replace("/","\\"):v for (r,k),v in pc.items()}; print("RESTORE ALL same as the PC:",g==e,len(g),len(e),[k for k in e if g.get(k)!=e[k]][:5]); close()
# the PC's folders are gone: restore into the original folders, Blue only, then Red
drives["Red"].unplug(); os.rename(P,P+".kept"); os.makedirs(P); restart("roots-gone",[("cannot be found","Leave it for now")])
step("restore-tab2",lambda:S["a"].keys("^6")); step("restore-orig-blue",rest(P),ANS,150,texts=True); print("back so far:",len(tree(P)))
drives["Red"].plug(); step("red-again",None,[("","Not now")]); 
step("restore-continue",lambda:S["a"].button("Continue the restore"),ANS,120,texts=True); close()
g=tree(P); k=tree(P+".kept"); print("ORIGINAL FOLDERS same as before:",g==k,len(g),len(k),[x for x in k if g.get(x)!=k[x]][:5],[x for x in g if x not in k][:5]); truth("after the restore in place")
# --- check, lost
restart("open9"); step("check",lambda:S["a"].menu("Tools->Check a drive..."),[("Check every copy","Check every copy"),("","OK")],120); step("drives",lambda:S["a"].keys("^3"),texts=True); close(); cli("sets",DB); truth("checked")
# --- an encrypted drive, a small full one, a lost one
restart("open10"); print(S["a"].alive())
drives["Vault"]=Drive("Vault",mb=3000)
def tick():
    a=S["a"]; time.sleep(2); x=a.dialogs()[0]; press(x,"Set it up as a backup drive"); time.sleep(1.5); x=a.dialogs()[0]; press(x,"Encrypt the files"); shot("vault-ticked"); press(x,"Set up drive"); time.sleep(2)
    x=a.dialogs()[0]; print(a.texts(x)); shot("vault-pass"); es=[c for c in x.descendants(class_name="Edit") if c.is_visible()]
    for e in es: e.set_edit_text("correct horse battery")
    shot("vault-pass2"); press(x,"OK") or press(x,"Set") or a.keys("{ENTER}")
step("plug-vault",tick,[("","Back up now"),("","Later"),("","Not now"),("","Close")],150,texts=True)
drives["Red"].unplug(); drives["Blue"].unplug(); time.sleep(2); close()
os.environ["BRODALF_PASSPHRASE"]="correct horse battery"; c,o=cli("restore",DB,r"C:\Users\Public\vaultback"); g=tree(r"C:\Users\Public\vaultback"); print("VAULT ALONE same as the PC:",g==tree(P),len(g)); cli("status",DB)
drives["Vault"].unplug(); restart("open11"); step("lost",lambda:S["a"].keys("^3")); step("lost2",lambda:S["a"].menu("Tools->Backup drives and extra places->#1->Mark it lost or broken..."),texts=True); print(S["a"].menus()[-6000:]); close()
cli("drive-lost",DB,"Blue","lost","--yes"); lost.add("Blue"); drives["Small"]=Drive("Small",mb=720); drives["Red"].plug(); truth("Blue lost")
restart("open12",[("","Not now")])
step("small",lambda:(drives["Small"].unplug(),time.sleep(2),drives["Small"].plug(),time.sleep(2)),SETUP,120,texts=True); step("small-again",lambda:(S["a"].keys("^b"),time.sleep(1),shot("menu-small"),S["a"].keys("{ESC}{ESC}"))); close(); truth("small drive full")
for d in drives.values(): d.delete()
