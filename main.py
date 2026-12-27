from lab import *
import random, hashlib, traceback, shutil, threading
random.seed(5)
def step(f):
    print("=====", f.__name__, time.strftime("%H:%M:%S"))
    try: f()
    except Exception: traceback.print_exc()
S={}
def dl(tag, press=None):
    for w in S['a'].dialogs():
        try:
            if w.class_name() in ('tooltips_class32',): continue
            print("DIALOG", tag, w.class_name()); print(S['a'].texts(w))
        except Exception as e: print(e)
def shot(n): S['a'].shot(n)
def front():
    try: S['a'].win.set_focus()
    except Exception as e: print("focus", e)
def head():
    "all texts of the main window but the lists"
    t=S['a'].texts(); print("\n".join(l for l in t.splitlines() if "''" not in l)[:3500])
def wait_idle(sec=100):
    t=time.time(); 
    while time.time()-t<sec:
        time.sleep(2)
        x=S['a'].texts()
        if "'Stop'" not in x and "'&Stop'" not in x: return
    print("STILL BUSY")
D=Path("C:/Users/Public/Work/Documents")
def setup():
    D.mkdir(parents=True)
    for i in range(300):
        p=D/f"folder {i%12}"/f"file {i}.txt"; p.parent.mkdir(exist_ok=True); p.write_bytes(random.randbytes(random.choice([10,2000,60000])))
    (D/"vault.hc").write_bytes(random.randbytes(250_000_000))
    (D/"Private").mkdir(); (D/"Private"/"diary.txt").write_text("dear diary"); (D/"Private"/"will.docx").write_text("my will")
    S['pics']=Drive("Pics",fs="exfat",mb=600); S['pr']=Path(S['pics'].root)/"Photos"; S['pr'].mkdir()
    for i in range(60): (S['pr']/f"IMG_{i:04}.jpg").write_bytes(random.randbytes(200_000))
    S['red']=Drive("Red",fs="ntfs",mb=2500); S['blue']=Drive("Blue",fs="exfat",mb=2500); S['green']=Drive("Green",fs="fat32",mb=2500)
    S['db']="C:/Users/Public/Work/my.brodalf"
    cli("new",S['db'],D,S['pr']); cli("scan",S['db'])
    cli("drive",S['db'],S['red'].root,"Red","--yes"); cli("drive",S['db'],S['blue'].root,"Blue","--yes")
def open_():
    S['a']=App(S['db'],wait=6); shot("01-open"); print(S['a'].menus()); head(); dl("open")
def backup_all():
    front(); S['a'].menu("Tools->Back up to every plugged-in drive"); time.sleep(1); shot("02-during"); dl("during"); wait_idle(); shot("03-after"); head(); dl("after")
def edit_quiet():
    # exFAT: contents change, same size and date (a camera tool, a tag editor that keeps the date)
    p=S['pr']/"IMG_0007.jpg"; st=p.stat(); b=bytearray(p.read_bytes()); b[1000:1010]=b"0123456789"; p.write_bytes(b); os.utime(p,ns=(st.st_atime_ns,st.st_mtime_ns))
    (D/"folder 1"/"file 1.txt").write_text("edited after the backup"); (D/"folder 1"/"brand new.txt").write_text("new one")
    time.sleep(3); front(); shot("04-edited-not-scanned"); head()
def backup2():
    front(); S['a'].button("Back up"); time.sleep(1.5); shot("05-backup-menu"); dl("menu"); S['a'].keys("{ESC}")
    S['a'].menu("Tools->Back up to every plugged-in drive"); time.sleep(1); wait_idle(); shot("06-after2"); head(); dl("after2")
    new=hashlib.sha256((S['pr']/"IMG_0007.jpg").read_bytes()).hexdigest()
    for d in ('red','blue'):
        for q in Path(S[d].root).rglob("*IMG_0007*"): print(d,q,"IS NEW" if hashlib.sha256(q.read_bytes()).hexdigest()==new else "is old")
def skip_rename():
    front(); wait_idle(); shot("07-before-skip")
    S['a'].close(); 
    cli("skip",S['db'],"--add","Private/",quiet=True); cli("scan",S['db'])
    S['a']=App(S['db'],wait=5); os.rename(D/"Private",D/"Family papers"); (D/"Family papers"/"deed.pdf").write_text("deed of the house")
    front(); S['a'].button("Scan now"); time.sleep(1); wait_idle(); shot("08-renamed-scan"); head(); dl("renamed")
    S['a'].close(); cli("skip",S['db'],"--reset",quiet=True)
    S['a']=App(S['db'],wait=5); front(); S['a'].menu("Tools->Back up to every plugged-in drive"); time.sleep(1); wait_idle(); shot("09-reset-backup"); head(); dl("reset")
    for d in ('red','blue'): print(d,[str(q) for q in Path(S[d].root).rglob("*deed*")])
def letters():
    # the photo disk away; the green disk (another disk) gets its letter
    front(); l=S['pics'].letters[0]; S['pics'].unplug(); time.sleep(4); shot("10-pics-away"); dl("pics away"); head()
    S['a'].button("Scan now"); time.sleep(2); wait_idle(); shot("11-scan-pics-away"); dl("scan pics away"); head()
    diskpart([f"select volume {S['green'].letters[0]}", f"remove letter={S['green'].letters[0]}", f"assign letter={l}"]); S['green'].letters=[l]
    (Path(l+":/")/"Photos").mkdir(); (Path(l+":/")/"Photos"/"other.jpg").write_text("other"); time.sleep(5); shot("12-green-at-letter"); dl("green"); head()
def add_new_drive():
    S['a'].keys("{ESC}"); front(); S['a'].button("Scan now"); time.sleep(2); wait_idle(); shot("13-scan-green"); dl("green scan"); head()
def pics_back():
    l=[x for x in "TSRQPO" if not os.path.exists(x+":\\")][0]
    diskpart([f"select vdisk file=\"{S['pics'].vhd}\"","attach vdisk"]); time.sleep(3); print(ps("Get-Volume | ft -a | out-string")); 
    time.sleep(3); shot("14-pics-back"); dl("pics back"); head()
def pull_mid():
    (D/"vault.hc").write_bytes(random.randbytes(250_000_000)); front()
    S['a'].keys("{ESC}"); S['a'].menu("Tools->Back up to every plugged-in drive"); time.sleep(2.0)
    S['blue'].unplug(); time.sleep(2); shot("15-pulled"); dl("pulled"); wait_idle(); shot("16-pulled-end"); dl("pulled end"); head()
    S['blue'].plug(); time.sleep(6); shot("17-replugged"); dl("replug"); head()
def end():
    S['a'].close(); 
    for c in ("roots","need","status","drives"): cli(c,S['db'])
    cli("skip",S['db'],"--root","Documents")
for f in (setup,open_,backup_all,edit_quiet,backup2,skip_rename,letters,add_new_drive,pics_back,pull_mid,end): step(f)
