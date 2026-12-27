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
        if q.is_file() and not q.name.startswith("family"): r[str(q.relative_to(root)).replace("\\","/")]=sha(q.read_bytes())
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
        if c.window_text().replace("&","").startswith(text): nm=c.window_text(); c.invoke(); print("  >>> chose",repr(nm)); return True
    return False
def walk(app,label,maxn=14,save=None,pref=(),wait=2.5,pick=None):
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
        if "Choose where" in t and pick:
            for c in app.uia(w).descendants(control_type="Edit"):
                if c.window_text().startswith("Folder"): c.set_edit_text(pick); print("  typed",pick)
            app.keys("{ENTER}"); time.sleep(1)
            if front(app) and "Choose where" in front(app).window_text(): press(app,front(app),"Choose this folder")
            continue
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


DB=H/"family.brodalf"; nd=[0]
def reset():
    global REC
    nd[0]+=1; REC.clear()
    if H.exists(): os.rename(H,f"C:/gone{nd[0]}")
    H.mkdir(); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
def newpc():
    nd[0]+=1; os.rename(H,f"C:/lost{nd[0]}"); H.mkdir(); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
def recover_gui(app,l,pref=()):
    d=front(app)
    if d: print("start dialog"); press(app,d,"Recover the database")
    else: app.menu("File->Recover the database from a backup drive...")
    walk(app,l,18,save="C:\\Home\\family.brodalf",pref=pref)
def enc(ps):
    for p in ps: (H/p).write_bytes(rng.randbytes(5000))
def sixty(n):
    for i in range(n): put(f"Documents/d{i}.txt")
    for i in range(n): put(f"Pictures/p{i}.jpg")
AS=[("Is this PC clean?","This PC is clean")]
def many(n):
    for i in range(n): put(f"Documents/d{i}.txt")
    for i in range(n): put(f"Pictures/p{i}.jpg")
def begin(n,label):
    reset(); many(n); red=Drive(label); cli("new",DB,H/"Documents",H/"Pictures"); cli("drive",DB,red.root,label); cli("backup",DB,"--plugged","--scan"); time.sleep(3); return red
def now(): return {p:v[-1] for p,v in REC.items()}
def bring(app,label,good):
    for i in range(2):
        app.keys("^1"); time.sleep(1); dump(app,app.win,f"{label}-tab1")
        try: app.button("Bring them up to date"); walk(app,f"{label}bring{i}",12,pref=AS)
        except Exception as e: print("no such button:",e)
        try: app.button("Look at them"); walk(app,f"{label}look{i}",12,pref=AS)
        except Exception as e: print("no such button:",e)
        compare(H,good,f"{label} after what the window offers next, {i+1}")
def A():
    """12 of 60 encrypted and backed up, 2 more, backed up; new PC"""
    red=begin(30,"Red"); good=now(); ps=sorted(good); rng.shuffle(ps)
    enc(ps[:12]); cli("backup",DB,"--plugged","--scan"); time.sleep(3); enc(ps[12:14]); print("tail",ps[12:14]); cli("backup",DB,"--plugged","--scan"); time.sleep(2)
    newpc(); app=App(); step("A recover",lambda: recover_gui(app,"Arec",AS)); compare(H,good,"A after recover and the restore offered")
    step("A bring",lambda: bring(app,"A",good)); app.close(); cli("catch-up",DB); compare(H,good,"A end"); red.unplug()
def D():
    """5 files edited, a vault saved, and 12 encrypted, found by one scan; new PC"""
    red=begin(50,"Tan"); put("Documents/vault.dat",rng.randbytes(9000)); cli("backup",DB,"--plugged","--scan"); time.sleep(3)
    ps=sorted(p for p in REC if "vault" not in p); rng.shuffle(ps); v=ps[:12]; mine=[p for p in ps[12:] if p.endswith("txt")][:5]
    for p in mine: put(p,tag="my work")
    put("Documents/vault.dat",rng.randbytes(9000))
    good=now(); enc(v); cli("backup",DB,"--plugged","--scan"); print("mine",mine)
    newpc(); app=App(); step("D recover",lambda: recover_gui(app,"Drec",AS)); compare(H,good,"D after recover and the restore offered (the vault may be the one before)")
    step("D log",lambda: (app.keys("^7"),time.sleep(1),dump(app,app.win,"Dtab7"))); step("D bring",lambda: bring(app,"D",good)); app.close(); cli("catch-up",DB); compare(H,good,"D end"); red.unplug()
def E():
    """5 files encrypted, no change known; new PC"""
    red=begin(30,"Grey"); good=now(); ps=sorted(good); rng.shuffle(ps); enc(ps[:5]); cli("backup",DB,"--plugged","--scan"); print("hit",ps[:5])
    newpc(); app=App(); step("E recover",lambda: recover_gui(app,"Erec",AS)); compare(H,good,"E after recover and the restore offered"); step("E bring",lambda: bring(app,"E",good)); app.close(); red.unplug()
def B():
    """9 files as a backup runs, then 91; same PC"""
    red=begin(60,"Blue"); good=now(); ps=sorted(good); rng.shuffle(ps)
    enc(ps[:9]); cli("backup",DB,"--plugged","--scan"); time.sleep(3); enc(ps[9:100]); mine=[p for p in ps[100:] if p.endswith("txt")][:3]
    for p in mine: put(p,tag="my work")
    app=App(DB,wait=6); step("B open",lambda: walk(app,"Bopen",6)); app.keys("^6"); time.sleep(1); dump(app,app.win,"Btab6")
    step("B restore",lambda: (app.button("Restore the changed files as they were"),os.makedirs("C:/Back",exist_ok=True),walk(app,"Brest",10,pref=AS,pick="C:\\Back")))
    app.close()
    hit={p:good[p] for p in ps[:100]}; have=files("C:/Back"); compare("C:/Back",hit,"B restored"); print("extra",[p for p in have if p not in hit]); print("mine",mine)
    red.unplug()
rng.seed(77)
step("B",B); step("A",A); step("D",D); step("E",E)
