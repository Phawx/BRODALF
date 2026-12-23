from lab import *
import traceback, hashlib, random, shutil, glob
sys.stdout.reconfigure(line_buffering=True, encoding="utf-8")
def step(f):
    print("\n##########", f.__name__, "##########", flush=True)
    try: f()
    except Exception: traceback.print_exc(file=sys.stdout)
P=Path("C:/pc"); P.mkdir(exist_ok=True); rnd=random.Random(3); G={}
def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def tree(d): return {str(p.relative_to(d)): sha(p) for p in Path(d).rglob("*") if p.is_file()}
def q(*a,**k): 
    r=cli(*a,quiet=True,**k)
    if r[0]: print("(",a[0],"exit",r[0],r[1][-300:],")")
    return r
def dlg(a):
    for d in a.dialogs():
        try: print("DIALOG",[c.window_text() for c in a.uia(d).descendants() if c.window_text()][:14])
        except Exception as e: print("DIALOG?",e)
def log_of(a):
    for c in a.win.descendants():
        if c.control_id()==102: return c.window_text()[-900:]
def window_kill_and_pull():
    # the window: pulled database disk in mid backup, then the drive pulled in mid backup, then the program ended in mid backup
    S=G["Stick"]=Drive("Stick",fs="fat32",mb=400); B=G["Green"]=Drive("Green",fs="exfat",mb=900); db=S.root+"on.brodalf"; src=P/"many"; src.mkdir()
    q("new",db,src); q("option",db,"reserve_mb","40"); q("drive",db,B.root,"Green2","--new")
    for i in range(500): (src/f"m{i}.bin").write_bytes(rnd.randbytes(3001))
    cli("backup",db,"Green2","--scan",quiet=True)
    for what in ("dbdisk","drive","kill"):
        for i in range(60): (src/f"{what}{i}.bin").write_bytes(rnd.randbytes(3_000_000))
        a=App(db,wait=9); dlg(a); a.shot(f"k-{what}-0")
        a.button("Back up"); time.sleep(.5); a.keys("{DOWN}{ENTER}"); time.sleep(.35); a.shot(f"k-{what}-1")
        if what=="dbdisk": S.unplug()
        elif what=="drive": B.unplug()
        else: a.p.kill(); a.p.wait()
        if what!="kill":
            time.sleep(9); a.shot(f"k-{what}-2"); dlg(a); print(log_of(a))
            (S if what=="dbdisk" else B).plug(); time.sleep(8); a.shot(f"k-{what}-3"); dlg(a); print(log_of(a)); a.keys("{ESC}"); a.close()
        else:
            a=App(db,wait=9); a.shot("k-kill-2"); dlg(a); print(log_of(a)); a.close()
        print(cli("status",db,quiet=True)[1][:900])
    cli("backup",db,"Green2","--scan"); cli("check",db,"Green2"); dst=P/"wr"; q("restore",db,dst); print("restore same", tree(dst)==tree(src))

def recover_window():
    # the PC is gone: the window recovers from an encrypted drive that hides names, then an older one
    pw="Zq-verysecret-Passw0rd"; env={"BRODALF_PASSPHRASE":pw,"BRODALF_NEW_PASSPHRASE":pw}
    src=P/"Fam"; src.mkdir(); [ (src/f"f{i}.txt").write_text(f"f{i}") for i in range(30) ]
    G["Green"].unplug(); G["Stick"].unplug(); E_=Drive("Enc",mb=500); db=P/"fam.brodalf"
    q("new",db,src); q("option",db,"reserve_mb","40"); q("passphrase",db,env=env); q("encrypt-database",db,"on",env=env); q("drive",db,E_.root,"Enc","--encrypt","--hide-names","--new",env=env); q("backup",db,"Enc","--scan",env=env)
    shutil.rmtree(src); db.unlink(); shutil.rmtree(os.environ["LOCALAPPDATA"]+"\\BRODALF",ignore_errors=True)
    a=App(None,wait=4); a.shot("r0"); dlg(a); a.keys("{ESC}"); 
    try: a.menu("File->Recover the database from a backup drive...")
    except Exception as e: print(e); a.keys("%f"); a.keys("r")
    time.sleep(4); a.shot("r1"); dlg(a); a.keys("{ENTER}"); time.sleep(3); a.shot("r2"); dlg(a); a.keys(pw+"{ENTER}"); time.sleep(4); a.shot("r3"); dlg(a); a.keys("{ENTER}"); time.sleep(6); a.shot("r4"); dlg(a); print(log_of(a)); a.keys("{ENTER}"); time.sleep(5); a.shot("r5"); dlg(a); print(log_of(a)); a.close()
for f in (window_kill_and_pull,recover_window): step(f)
