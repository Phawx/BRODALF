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
AS=[("Is this PC clean?","This PC is clean"),("as they were before","Restore everything as it was before"),("as they were before","Restore the files as they were before"),("as they were before","Restore them as they were"),("Take the files as they were before","Take the files as they were before")]
def A():
    """12 of 60 encrypted and backed up, 2 more, backed up; new PC, window"""
    reset(); sixty(30); good={p:v[-1] for p,v in REC.items()}; ps=sorted(good); rng.shuffle(ps)
    red=Drive("Red"); cli("new",DB,H/"Documents",H/"Pictures"); cli("drive",DB,red.root,"Red"); cli("backup",DB,"--plugged","--scan"); time.sleep(3)
    enc(ps[:12]); cli("backup",DB,"--plugged","--scan"); time.sleep(3); enc(ps[12:14]); print("tail",ps[12:14]); cli("backup",DB,"--plugged","--scan"); time.sleep(2)
    newpc(); app=App()
    step("A recover",lambda: recover_gui(app,"Arec",AS)); step("c",lambda: compare(H,good,"A after recover+restore as before"))
    step("A bring up",lambda: (app.button("Bring them up to date"),walk(app,"Abring",12,pref=AS))); step("c",lambda: compare(H,good,"A after Bring them up to date"))
    step("A bring up 2",lambda: (app.button("Bring them up to date"),walk(app,"Abring2",12,pref=AS))); step("c",lambda: compare(H,good,"A after Bring them up to date, again"))
    app.close(); cli("status",DB); red.unplug()
def B():
    """a backup runs as the attack begins (9 files), then the rest; same PC, window"""
    reset(); sixty(60); good={p:v[-1] for p,v in REC.items()}; ps=sorted(good); rng.shuffle(ps)
    red=Drive("Grey"); cli("new",DB,H/"Documents",H/"Pictures"); cli("drive",DB,red.root,"Grey"); cli("backup",DB,"--plugged","--scan"); time.sleep(3)
    enc(ps[:9]); cli("backup",DB,"--plugged","--scan"); time.sleep(3); enc(ps[9:100]); print("head",ps[:9])
    app=App(DB,wait=6); step("B open",lambda: walk(app,"Bopen",6,pref=[("zzz","Leave")]))
    def rest(l,b):
        app.keys("^6"); time.sleep(1); dump(app,app.win,l+"tab"); app.button(b)
        walk(app,l,10,pref=AS)
    step("B restore changed",lambda: rest("Brest","Restore the changed files as they were")); step("c",lambda: [print(r) or compare(r,good,"B "+str(r)) for r in [H]+[q for q in Path("C:/").iterdir() if q.is_dir() and "estore" in q.name]+[q for q in H.iterdir() if q.is_dir()]])
    app.close(); print("dirs",[str(q) for q in Path("C:/").iterdir()],[str(q) for q in H.iterdir()]); red.unplug()
def C():
    """Green small and full; Blue has the newest; both PC and Blue gone"""
    reset(); big=lambda n: b"PK\3\4"+rng.randbytes(n<<20)
    for i in range(10): put(f"Documents/d{i}.txt")
    put("Documents/thesis.docx",big(40))
    for i in range(3): put(f"Pictures/p{i}.jpg",b"\xff\xd8\xff\xe0"+rng.randbytes(20<<20))
    v1={p:v[-1] for p,v in REC.items()}
    g=Drive("Green",mb=330); b=Drive("Blue",mb=2000); cli("new",DB,H/"Documents",H/"Pictures"); cli("option",DB,"reserve_mb","100"); cli("drive",DB,g.root,"Green"); cli("drive",DB,b.root,"Blue")
    cli("backup",DB,"--plugged","--scan"); 
    for i in range(3,8): put(f"Pictures/p{i}.jpg",b"\xff\xd8\xff\xe0"+rng.randbytes(20<<20))
    cli("backup",DB,"--plugged","--scan"); put("Documents/thesis.docx",big(45)); put("Documents/d1.txt"); cli("backup",DB,"--plugged","--scan"); b.unplug()
    newpc(); app=App(); step("C recover",lambda: recover_gui(app,"Crec"))
    print("thesis there:",(H/"Documents/thesis.docx").exists()); step("C bring",lambda: (app.button("Bring them up to date"),walk(app,"Cbring",10)))
    step("C tab",lambda: (app.keys("^6"),dump(app,app.win,"Ctab6"),app.keys("^1"),dump(app,app.win,"Ctab1")))
    print("thesis there:",(H/"Documents/thesis.docx").exists()); app.close(); compare(H,{p:v_[-1] for p,v_ in REC.items()},"C end"); cli("restore",DB,H); cli("restore-plan",DB); cli("search",DB,"thesis"); g.unplug()
def D():
    """5 files edited by the person and 12 encrypted by the attack found by one scan; new PC, defaults"""
    reset(); sixty(50); ps=sorted(REC); rng.shuffle(ps); v=ps[:12]; mine=[p for p in ps[12:] if p.endswith("txt")][:5]
    red=Drive("Tan"); cli("new",DB,H/"Documents",H/"Pictures"); cli("drive",DB,red.root,"Tan"); cli("backup",DB,"--plugged","--scan"); time.sleep(3)
    for p in mine: put(p,tag="my work")
    good={p:v_[-1] for p,v_ in REC.items()}; enc(v); cli("backup",DB,"--plugged","--scan"); print("mine",mine)
    newpc(); app=App(); step("D recover",lambda: recover_gui(app,"Drec",AS)); step("c",lambda: compare(H,good,"D after recover+restore as before, defaults")); app.close(); cli("catch-up",DB); red.unplug()
rng.seed(78)
def C2(app):
    step("C2 continue",lambda: (app.button("Continue the restore"),walk(app,"C2cont",6)))
    def row():
        from pywinauto.controls.common_controls import ListViewWrapper
        app.keys("^1"); time.sleep(1)
        for lv in app.win.descendants(class_name="SysListView32"):
            if lv.is_visible() and lv.item_count()>5:
                for k in range(lv.item_count()):
                    if "thesis" in lv.get_item(k,0).text(): lv.get_item(k,0).ensure_visible(); lv.get_item(k,0).click(); time.sleep(2); dump(app,app.win,"C2thesis"); return
        print("no row")
    step("C2 thesis row",row)
    step("C2 warnings",lambda: (app.button("1 warning"),time.sleep(1),dump(app,app.win,"C2warn")))
_o=App.close
def cl(self):
    global HOOK
    if HOOK: HOOK=False; C2(self)
    _o(self)
HOOK=True; App.close=cl
step("C",C)
