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
def failed_test_catchup():
    G["Red"]=R=Drive("Red",mb=700); G["Blue"]=B=Drive("Blue",fs="exfat",mb=900)
    D=P/"Docs"; D.mkdir()
    for i in range(40): (D/f"d{i}.txt").write_text(f"doc {i} v1")
    db=P/"fam.brodalf"; q("new",db,D); q("option",db,"reserve_mb","40"); q("scan",db); q("drive",db,R.root,"Red","--new"); q("backup",db,"Red"); shutil.copytree(D,P/"v1")
    for i in range(5): (D/f"d{i}.txt").write_text(f"doc {i} v2")
    q("drive",db,B.root,"Blue","--new"); q("backup",db,"Blue","--scan")
    R.unplug(); R.plug()
    cli("drive-test",db,"Red","write","--yes",timeout=900); R.unplug(); R.plug()
    for f in list(Path(R.root).rglob("test-*.bin"))[:3]:
        with open(f,"r+b") as h: h.write(rnd.randbytes(70000))
    cli("drive-test",db,"Red","read",timeout=900); q("backup",db,"Blue","--scan")
    shutil.rmtree(D); shutil.copytree(P/"v1",D); db.unlink()
    cli("recover",B.root,P/"rec.brodalf"); print(cli("status",P/"rec.brodalf","Red",quiet=True)[1])
    a=App(P/"rec.brodalf",wait=8); a.shot("a1-before"); dlg(a)
    a.keys("{ENTER}"); time.sleep(6); a.shot("a2-after"); dlg(a); print(log_of(a)); print(sorted(os.listdir(D))[:8],(D/"d1.txt").read_text()); a.close()
    # Red cannot be trusted; was v1 kept?
    print("v1 of d1 still on this PC:", any(sha(p)==sha(P/"v1"/"d1.txt") for p in D.rglob("*") if p.is_file()))
def damaged_db_window():
    src=P/"S"; src.mkdir()
    for i in range(300): (src/f"s{i}.txt").write_text(f"s {i}")
    db=P/"s.brodalf"; A=G["Blue"]; C=G["Green"]=Drive("Green",mb=400)
    q("new",db,src); q("option",db,"reserve_mb","40"); q("scan",db); q("drive",db,A.root,"Blue","--new"); q("drive",db,C.root,"Green","--new"); q("backup",db,"Blue","Green"); q("check",db,"Blue"); q("check",db,"Green")
    good=db.read_bytes(); N=len(good)//4096; print("pages",N)
    from PIL import ImageGrab
    bad=P/"bad.brodalf"; n=0; t=time.time()
    for pg in list(range(10,60,2))+list(range(60,N,11)):
        if time.time()-t>420: break
        b=bytearray(good); b[pg*4096+50]^=1
        for x in ("","-wal",".lock"): Path(str(bad)+x).unlink(missing_ok=True)
        bad.write_bytes(bytes(b))
        try:
            a=App(bad,wait=5); print("== page",pg); dlg(a); print("  log:",repr(log_of(a))[-420:])
            r=a.win.rectangle(); ImageGrab.grab(bbox=(r.left,r.top,r.right,r.top+300)).resize(((r.right-r.left)*2//3,200)).save(OUT/f"p{pg:03}.png")
            a.p.kill(); a.p.wait()
        except Exception as e: print("page",pg,e)
def pull_catchup():
    D=P/"Big"; D.mkdir(); B=G["Blue"]=Drive("Blue",mb=900); db=P/"b.brodalf"
    for i in range(20): (D/f"b{i}.bin").write_bytes(rnd.randbytes(9_000_000))
    q("new",db,D); q("option",db,"reserve_mb","40"); q("scan",db); shutil.copytree(D,P/"bv1")
    for i in range(20): (D/f"b{i}.bin").write_bytes(rnd.randbytes(9_000_000))
    q("drive",db,B.root,"Blue","--new"); q("scan",db); q("backup",db,"Blue"); v2=tree(D)
    shutil.rmtree(D); shutil.copytree(P/"bv1",D); v1=tree(P/"bv1"); q("recover",B.root,P/"brec.brodalf")
    for t in (.4,.9,.2):
        p=subprocess.Popen([CLI,"catch-up",str(P/"brec.brodalf")],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(t); B.unplug(); o=p.communicate(timeout=200)[0].decode("utf8","replace")
        now=tree(D); print("pull after",t,"exit",p.returncode,o[-1200:]); print("v2 in place",sum(now.get(k)==v2[k] for k in v2),"v1 still on PC",sum(h in now.values() for h in v1.values()),"other",[k for k in now if k not in v2][:4])
        B.plug(); print(q("need",P/"brec.brodalf")[1][:700])
    cli("catch-up",P/"brec.brodalf"); now=tree(D); print("v2",sum(now.get(k)==v2[k] for k in v2),len(now)); cli("scan",P/"brec.brodalf"); cli("need",P/"brec.brodalf")
def stick_db_pull():
    S=G["Stick"]=Drive("Stick",fs="fat32",mb=400); B=G["Green"]=Drive("Green",mb=700); db=S.root+"on.brodalf"; src=P/"many"; src.mkdir()
    for i in range(4000): (src/f"m{i}.bin").write_bytes(rnd.randbytes(3000))
    q("new",db,src); q("option",db,"reserve_mb","40"); q("drive",db,B.root,"Green2","--new")
    for t in (1.0,2.0):
        p=subprocess.Popen([CLI,"backup",db,"Green2","--scan"],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.STDOUT); time.sleep(t); S.unplug()
        try: o=p.communicate(timeout=100)[0].decode("utf8","replace"); print("db disk pulled after",t,"exit",p.returncode,o[-1500:])
        except subprocess.TimeoutExpired: print("STILL WAITING after 100 s"); p.kill()
        S.plug(); print(os.listdir(S.root)); cli("status",db)
    cli("backup",db,"Green2","--scan"); cli("check",db,"Green2")
def secrets():
    pw="Zq-verysecret-Passw0rd"; env={"BRODALF_PASSPHRASE":pw,"BRODALF_NEW_PASSPHRASE":pw}
    src=P/"Sec"; src.mkdir(); (src/"UNIQUENAMExyz.txt").write_text("UNIQUECONTENTxyz")
    E_=G["Enc"]=Drive("Enc",mb=400); db=P/"sec.brodalf"
    q("new",db,src); q("option",db,"reserve_mb","40"); q("passphrase",db,env=env); q("encrypt-database",db,"on",env=env); q("drive",db,E_.root,"Enc","--encrypt","--hide-names","--new",env=env); cli("backup",db,"Enc","--scan",env=env)
    a=App(db,wait=5); a.shot("s1-pass"); dlg(a); a.keys(pw+"{ENTER}"); time.sleep(5); a.shot("s2-open"); dlg(a); a.p.kill(); a.p.wait()
    print(ps("Get-ChildItem $env:LOCALAPPDATA\\BRODALF -Recurse | select FullName,Length | ft -auto | out-string -width 200"))
    import re
    for pat in (pw,"UNIQUENAMExyz","UNIQUECONTENTxyz"):
        hits=[]
        for base in (os.environ["LOCALAPPDATA"]+"\\BRODALF",os.environ["TEMP"],E_.root,"C:\\pc"):
            for p in Path(base).rglob("*"):
                try:
                    if p.is_file() and p.stat().st_size<3e8:
                        b=p.read_bytes()
                        if pat.encode() in b or pat.encode("utf-16le") in b: hits.append(str(p))
                except Exception: pass
        print("found",pat[:4]+"...",hits)
    E_.unplug(); b=E_.vhd.read_bytes(); print("raw disk:",[p[:4] for p in (pw,"UNIQUENAMExyz","UNIQUECONTENTxyz") if p.encode() in b or p.encode("utf-16le") in b])

def window_kill_and_pull():
    # the window: pulled database disk in mid backup, then the drive pulled in mid backup, then the program ended in mid backup
    S=G["Stick"]; B=G["Green"]; db=S.root+"on.brodalf"; src=P/"many"
    for i in range(4000): (src/f"m{i}.bin").write_bytes(rnd.randbytes(3001))
    cli("backup",db,"Green2","--scan",quiet=True)
    for what in ("dbdisk","drive","kill"):
        for i in range(4000): (src/f"{what}{i}.bin").write_bytes(rnd.randbytes(3002))
        a=App(db,wait=9); dlg(a); a.shot(f"k-{what}-0")
        a.button("Back up"); time.sleep(.5); a.keys("{DOWN}{ENTER}"); time.sleep(1.5); a.shot(f"k-{what}-1")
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
for f in (pull_catchup,stick_db_pull,window_kill_and_pull): step(f)
