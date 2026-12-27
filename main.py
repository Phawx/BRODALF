import sys,os,time,hashlib,random,shutil,traceback,subprocess
sys.stdout.reconfigure(encoding="utf-8",errors="replace")
from lab import *
from pathlib import Path
rng=random.Random(5); H=Path("C:/Home"); REC={}   # path -> list of sha (newest last)
WORDS="alpha beta gamma delta mother holiday letter garden invoice".split()
def sha(b): return hashlib.sha256(b).hexdigest()
def body(p,tag):
    if p.endswith(".txt"): return (tag+" "+" ".join(rng.choice(WORDS) for _ in range(rng.randint(50,300)))).encode()
    return b"\xff\xd8\xff\xe0\0\x10JFIF\0"+rng.randbytes(rng.randint(3000,60000))
def put(p,b=None,tag="v"):
    b=b or body(p,f"{p} {tag}{len(REC.get(p,[]))}"); q=H/p; q.parent.mkdir(parents=True,exist_ok=True); q.write_bytes(b); REC.setdefault(p,[]).append(sha(b))
def files(root):
    r={}
    for q in Path(root).rglob("*"):
        if q.is_file(): r[str(q.relative_to(root)).replace("\\","/")]=sha(q.read_bytes())
    return r
def step(name,fn):
    print(f"\n======== {name}",flush=True)
    try: return fn()
    except Exception: traceback.print_exc(file=sys.stdout)
n=[0]
def front(app):
    ds=app.dialogs(); 
    return ds[0] if ds else None
def dump(app,w,label):
    n[0]+=1; app.shot(f"{n[0]:03d}-{label}")
    try:
        t=[]
        for c in app.uia(w).descendants():
            s=c.window_text().strip()
            if s and c.friendly_class_name() not in("TitleBar","MenuBar","MenuItem","ScrollBar")+SKIPT: t.append(f"    <{c.friendly_class_name()}> {s[:900]!r}")
        print(f"--- {n[0]:03d} {label}: [{w.class_name()}] {w.window_text()!r}"); seen=set()
        for x in t[:70]:
            if x not in seen: print(x); seen.add(x)
    except Exception as e: print("dump failed",e); print(app.texts(w))
PREF=[("cannot be found","Restore it from my"),("lacks most","Restore it from my"),("Restore the backup root","Restore")]
SKIPT=("TreeItem","SplitButton","Toolbar","ListItem","Pane","TreeView","Menu","TabItem","ComboBox","Progress","Image","Thumb")
def press(app,w,text):
    for c in app.uia(w).descendants(control_type="Button"):
        if c.window_text().replace("&","").startswith(text): c.invoke(); print("  >>> chose",repr(c.window_text())); return True
    return False
def walk(app,label,maxn=14,save=None,pref=(),wait=2.5):
    """follows every dialog: the default button, or for a question that names what to do the one of PREF"""
    idle=0; last=None
    for i in range(maxn):
        time.sleep(1.3); w=front(app)
        if not w:
            idle+=1
            if idle>3: break
            continue
        idle=0; t=w.window_text(); dump(app,w,f"{label}-{i}")
        alltext=" ".join(c.window_text() for c in app.uia(w).descendants()) if "Choose where" not in t else ""
        try: w.set_focus()
        except Exception as e: print("focus",e)
        if "keep your database" in t and save:
            app.keys("%n"); app.keys("^a"); app.keys(save); app.keys("{ENTER}"); print("  typed",save); time.sleep(1); continue
        done=False
        for k,bt in list(pref)+PREF:
            if k in alltext and press(app,w,bt): done=True; break
        if not done: app.keys("{ENTER}"); print("  pressed Enter")
    dump(app,app.win,f"{label}-main")
def compare(where,exp,label):
    have=files(where) if Path(where).exists() else {}
    bad=[]
    for p,s in exp.items():
        g=have.get(p)
        if g!=s: bad.append((p,"missing" if g is None else ("older v%d"%REC[p].index(g) if g in REC.get(p,[]) else "FOREIGN")))
    print(f"#### compare {label}: {len(exp)} expected, {len(bad)} not right",bad[:30]); return bad

def base():
    for i in range(24): put(f"Documents/{rng.choice(['','Letters/','Tax 2025/'])}d{i}.txt")
    for i in range(20): put(f"Pictures/{rng.choice(['2020/','2021/'])}p{i}.jpg")
DB=H/"family.brodalf"; nd=[0]
def lose():
    nd[0]+=1; os.rename(H,f"C:/lost{nd[0]}"); H.mkdir(); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
def P(end): return [k for k in REC if k.split("/")[-1]==end][0]
def recover_gui(app,l): app.menu("File->Recover the database from a backup drive..."); walk(app,l,18,save="C:\\Home\\family.brodalf")
def fin(app,l):
    app.close(); cli("status",DB); cli("need",DB); print("have:",sorted(files(H)))
def story1():
    global red,blue
    base(); red=Drive("Red"); blue=Drive("Blue",fs="exfat")
    cli("new",DB,H/"Documents",H/"Pictures"); cli("drive",DB,red.root,"Red"); cli("drive",DB,blue.root,"Blue")
    cli("backup",DB,"--plugged","--scan"); blue.unplug()
    for i in(0,1,2): put(P(f"d{i}.txt"))
    cli("backup",DB,"--plugged","--scan"); red.unplug(); blue.plug()
    for i in(1,3,4): put(P(f"d{i}.txt"))
    put("Documents/new1.txt"); put("Pictures/2021/new2.jpg")
    q=P("d7.txt"); os.unlink(H/q); REC.pop(q); q=P("p5.jpg"); nq=q.replace("p5","beach"); os.rename(H/q,H/nq); REC[nq]=REC.pop(q)
    cli("backup",DB,"--plugged","--scan"); blue.unplug(); final={p:v[-1] for p,v in REC.items()}
    lose(); red.plug(); app=App()
    step("1 recover",lambda: recover_gui(app,"s1rec")); step("c",lambda: compare(H,final,"s1 Red only"))
    step("1 plug blue",lambda: (blue.plug(),time.sleep(5),walk(app,"s1blue",16))); step("c",lambda: compare(H,final,"s1 Blue plugged, defaults"))
    fin(app,"s1")
def enc(ps,ren=False):
    for p in ps:
        b=rng.randbytes(4000)
        if ren: (H/p).unlink(); (H/(p+".locked")).write_bytes(b)
        else: (H/p).write_bytes(b)
def story2():
    """ransomware: 9 files, backed up; then all the rest, held back; the PC is wiped"""
    global DB
    for v in (red,blue): v.plug() if not os.path.exists(v.root) else None
    good={p:v[-1] for p,v in REC.items()}; cli("scan",DB); cli("catch-up",DB); cli("backup",DB,"--plugged","--scan"); compare(H,good,"s2 before")
    blue.unplug(); ps=sorted(good); rng.shuffle(ps); enc(ps[:9]); cli("backup",DB,"--plugged","--scan"); time.sleep(2); enc(ps[9:16]); cli("backup",DB,"--plugged","--scan"); enc(ps[16:],True); cli("backup",DB,"--plugged","--scan")
    lose(); app=App(); step("2 recover",lambda: recover_gui(app,"s2rec")); step("c",lambda: compare(H,good,"s2 Red, defaults"))
    step("2 plug blue",lambda: (blue.plug(),time.sleep(5),walk(app,"s2blue",16))); step("c",lambda: compare(H,good,"s2 Blue plugged"))
    fin(app,"s2")
step("story1",story1); step("story2",story2)
