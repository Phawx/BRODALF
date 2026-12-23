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
def db_disk_long():
    S=G["Stick"]=Drive("Stick",fs="fat32",mb=400); B=G["Green"]=Drive("Green",mb=900); db=S.root+"on.brodalf"; src=P/"many"; src.mkdir()
    q("new",db,src); q("option",db,"reserve_mb","40"); q("drive",db,B.root,"Green2","--new")
    for back in (None,12):
        for i in range(60): (src/f"n{back}{i}.bin").write_bytes(rnd.randbytes(3_000_000))
        a=App(db,wait=9); dlg(a); a.button("Back up"); time.sleep(.5); a.keys("{DOWN}{ENTER}"); time.sleep(.35); S.unplug(); t=time.time(); print("pulled"); shown=False
        for k in range(12):
            if back and k*8>=back and not os.path.exists(S.root): S.plug(); print("%.0f s: plugged in again"%(time.time()-t))
            time.sleep(7); a.shot(f"d-{back}-{k:02}"); print("%.0f s"%(time.time()-t), "dialogs",len(a.dialogs()), repr(log_of(a))[-330:])
            if a.dialogs() and not shown: dlg(a); shown=True
            if shown and k>4: break
        if not os.path.exists(S.root): S.plug()
        a.keys("{ENTER}"); time.sleep(6); a.shot(f"d-{back}-end"); dlg(a); print(repr(log_of(a))[-600:]); a.keys("{ESC}"); a.close(); print(cli("status",db,quiet=True)[1][:700])
    cli("backup",db,"Green2","--scan"); cli("check",db,"Green2")
def recover_window0():
    # the PC is gone: the window recovers from an encrypted drive that hides names, then an older one
    pw="Zq-verysecret-Passw0rd"; env={"BRODALF_PASSPHRASE":pw,"BRODALF_NEW_PASSPHRASE":pw}
    src=P/"Fam"; src.mkdir(); [ (src/f"f{i}.txt").write_text(f"f{i}") for i in range(30) ]
    E_=Drive("Enc",mb=500); db=P/"fam.brodalf"
    q("new",db,src); q("option",db,"reserve_mb","40"); q("passphrase",db,env=env); q("encrypt-database",db,"on",env=env); q("drive",db,E_.root,"Enc","--encrypt","--hide-names","--new",env=env); q("backup",db,"Enc","--scan",env=env)
    shutil.rmtree(src); db.unlink(); shutil.rmtree(os.environ["LOCALAPPDATA"]+"\\BRODALF",ignore_errors=True)
    a=App(None,wait=4); a.shot("r0"); dlg(a); a.keys("{ESC}"); 
    try: a.menu("File->Recover the database from a backup drive...")
    except Exception as e: print(e); a.keys("%f"); a.keys("r")
    time.sleep(4); a.shot("r1"); dlg(a); a.keys("{ENTER}"); time.sleep(3); a.shot("r2"); a.keys("{ENTER}"); time.sleep(3); a.shot("r2b"); dlg(a); a.keys(pw+"{ENTER}"); time.sleep(4); a.shot("r3"); dlg(a); a.keys("{ENTER}"); time.sleep(6); a.shot("r4"); dlg(a); print(log_of(a)); a.keys("{ENTER}"); time.sleep(5); a.shot("r5"); dlg(a); print(log_of(a)); a.close(); E_.unplug()
for f in (recover_window0,db_disk_long): step(f)
