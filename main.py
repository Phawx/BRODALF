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
            if s and c.friendly_class_name() not in("TitleBar","MenuBar","MenuItem","ScrollBar","Thumb"): t.append(f"    <{c.friendly_class_name()}> {s[:900]!r}")
        print(f"--- {n[0]:03d} {label}: [{w.class_name()}] {w.window_text()!r}"); seen=set()
        for x in t[:70]:
            if x not in seen: print(x); seen.add(x)
    except Exception as e: print("dump failed",e); print(app.texts(w))
def walk(app,label,maxn=14,save=None,keys=None,quiet=2.5):
    """presses Enter (the default) in every dialog; save: file name typed into a save dialog"""
    idle=0
    for i in range(maxn):
        time.sleep(1.2); w=front(app)
        if not w:
            idle+=1
            if idle*1.2>quiet*2: break
            continue
        idle=0; dump(app,w,f"{label}-{i}")
        try: w.set_focus()
        except Exception as e: print("focus",e)
        if save and any(c.class_name()=="Edit" for c in w.descendants()) and w.class_name()=="#32770" and any("File name" in c.window_text() for c in w.descendants()):
            app.keys("%n"); app.keys("^a"); app.keys(save.replace("(","{(}")); app.keys("{ENTER}"); print("  typed",save)
        elif keys and i in keys: app.keys(keys[i]); print("  keys",keys[i])
        else: app.keys("{ENTER}"); print("  pressed Enter")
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
DB=H/"family.brodalf"; ndir=[0]
def lose():
    ndir[0]+=1; os.rename(H,f"C:/lost{ndir[0]}"); H.mkdir(); shutil.rmtree(Path(os.environ["LOCALAPPDATA"])/"BRODALF",ignore_errors=True)
def main():
    base()
    red=Drive("Red"); blue=Drive("Blue",fs="exfat")
    cli("new",DB,H/"Documents",H/"Pictures"); cli("drive",DB,red.root,"Red"); cli("drive",DB,blue.root,"Blue")
    cli("backup",DB,"--plugged","--scan"); blue.unplug()
    for i in(0,1,2): p=[k for k in REC if f"d{i}.txt" in k][0]; put(p)
    cli("backup",DB,"--plugged","--scan"); red.unplug(); blue.plug()
    for i in(1,3,4): p=[k for k in REC if f"/d{i}.txt" in k or k.endswith(f"d{i}.txt")][0]; put(p)
    put("Documents/new1.txt"); put("Pictures/2021/new2.jpg")
    q=[k for k in REC if k.endswith("d7.txt")][0]; os.unlink(H/q); gone=REC.pop(q); print("deleted",q)
    q=[k for k in REC if k.endswith("p5.jpg")][0]; nq=q.replace("p5","beach"); os.rename(H/q,H/nq); REC[nq]=REC.pop(q); print("renamed",q,nq)
    cli("backup",DB,"--plugged","--scan"); blue.unplug()
    final={p:v[-1] for p,v in REC.items()}
    lose(); red.plug()
    app=App()
    step("start",lambda: walk(app,"start",3))
    step("recover menu",lambda: (app.menu("File->Recover the database from a backup drive..."),walk(app,"recover",16,save="C:\\Home\\family.brodalf")))
    step("compare",lambda: compare(H,final,"after recover+defaults (Red only)"))
    def rest():
        for t in ("Restore everything","Restore"):
            try: app.button(t); print("pressed",t); break
            except Exception as e: print(e)
        walk(app,"restore",12)
    step("tab restore",lambda: (app.keys("^4"),dump(app,app.win,"tab4"),app.keys("^3"),dump(app,app.win,"tab3")))
    step("restore",rest); step("compare",lambda: compare(H,final,"after restore (Red only)"))
    step("plug blue",lambda: (blue.plug(),time.sleep(4),walk(app,"blue",14)))
    step("compare",lambda: compare(H,final,"after Blue plugged and defaults"))
    print(app.menus())
    app.close(); cli("status",DB); cli("need",DB); cli("scan",DB); cli("catch-up",DB); compare(H,final,"after CLI catch-up")
step("main",main)
