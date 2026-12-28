from lab import *
from ids import ID
import world, random, shutil, traceback, hashlib
from world import contents, TYPES
def tree(top):
    out={}
    for d,_,ns in os.walk(top):
        for n in ns:
            p=os.path.join(d,n); out[os.path.relpath(p,top).replace("\\","/")]=open(p,"rb").read()
    return out
class W:  # a PC of its own for each story
    def __init__(s,name,n=120,seed=1):
        s.name=name; s.r=random.Random(seed); s.t=Path("C:/q")/name; s.docs=s.t/"Docs"; s.docs.mkdir(parents=True); s.db=s.t/"my.brodalf"; s.out=s.t/"Restored"; s.out.mkdir()
        for i in range(n):
            e=TYPES[i%len(TYPES)]; s.w(f"d{i%8}/f{i}.{e}",contents(s.r,e,3000))
        s.red=Drive(name+"R",mb=600); s.blue=Drive(name+"B",mb=600)
        cli("new",s.db,s.docs); cli("scan",s.db); cli("drive",s.db,s.red.root,"Red"); cli("drive",s.db,s.blue.root,"Blue"); cli("backup",s.db,"--plugged")
    def w(s,rel,b): p=s.docs/rel; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(b)
    def hit(s,fs,way):
        for p in fs:
            b=(s.docs/p).read_bytes()
            if way=="small":
                o=bytearray(b)
                for i in range(128,len(b),192): o[i:i+64]=s.r.randbytes(len(b[i:i+64]))
                s.w(p,bytes(o))
            elif way=="full": s.w(p,s.r.randbytes(len(b)))
            else: s.w(p+".locked",s.r.randbytes(len(b))); (s.docs/p).unlink()
def names(w):
    try:
        from pywinauto import Desktop
        u=Desktop(backend="uia").window(handle=w.handle); r=[]
        for c in [u.wrapper_object()]+u.descendants():
            t=c.window_text()
            if t and len(t)>1: r.append(f"{c.element_info.control_type}: {t}")
        return "\n    ".join(r)
    except Exception as e: return "uia: "+repr(e)[:200]
def walk(app,name,dest,quiet=10,most=14,choose={}):
    """Goes through every dialog with its default button; types dest in the folder picker."""
    last=time.time(); k=0; choose={**CLEAN,**choose}
    while time.time()-last<quiet and k<most and app.alive():
        ds=[d for d in app.dialogs() if d.is_enabled()]; ds=[d for d in ds if d.class_name()=="#32770" or "BRODALF" in d.window_text()]
        if not ds: time.sleep(.5); continue
        d=ds[0]; time.sleep(.8); k+=1
        try:
            n=names(d); print(f"  -- dialog {name}-{k}: {d.window_text()!r}\n    {n[:4500]}"); app.shot(f"{name}-{k}")
            try: d.set_focus()
            except Exception: pass
            if "Choose this folder" in n or "Folder:" in n:
                e=[c for c in d.descendants(class_name="Edit") if c.is_visible()]
                e[-1].set_text(str(dest)); time.sleep(.3); app.button("Choose this folder",d)
            else:
                b=next((b for t,b in choose.items() if t in n),None)
                if b:
                    u=Desktop(backend="uia").window(handle=d.handle)
                    c=[c for c in u.descendants(control_type="Button") if c.window_text().startswith(b)]; print("   pressing",c[0].window_text() if c else "NO SUCH "+b); c[0].invoke() if c else app.keys("{ENTER}")
                else: app.keys("{ENTER}")
        except Exception as ex: print("   step:",repr(ex)[:300]); app.keys("{ENTER}")
        time.sleep(1); last=time.time()
from pywinauto import Desktop
CLEAN={"Is this PC clean?":"This PC is clean"}
def strip(t): return {(p[5:] if p.startswith("Docs/") else p):b for p,b in t.items()}
def says(app): 
    r=[]
    for c in app.win.descendants():
        t=c.window_text()
        if c.is_visible() and c.control_id() in (102,123,125,132,ID["ID_REST_TEXT"],ID["ID_REST_PLAN"],ID["ID_REST_LABEL"]) and t: r.append(f"    {c.control_id()}: {t[-1500:]}")
    print("SAYS\n"+"\n".join(r))
def cmd(app,i): app.win.post_message(0x111,ID[i],0)
def cmp(what,want,got):
    bad=[(p,"missing" if p not in got else "extra" if p not in want else "other") for p in sorted(set(want)|set(got)) if want.get(p)!=got.get(p)]
    print(f"RESULT {what}: {len(want)} expected, {len(got)} there, {len(bad)} differ {bad[:8]}")
def step(f):
    try: print("\n=======",f.__name__); f()
    except Exception: traceback.print_exc(file=sys.stdout)
def tab(app,n): app.win.post_message(0x111,ID["ID_M_TAB_FIRST"]+n,0); time.sleep(1)
def restore(w,what,name,out,choose={}):
    out.mkdir(exist_ok=True,parents=True); a=App(w.db,wait=8); a.shot(name+"-open"); cmd(a,what); walk(a,name,out,choose=choose); tab(a,5); a.shot(name+"-done"); says(a); a.close(); return strip(tree(out))
def small(seed):
    w=W("small%d"%seed,n=200,seed=seed); good=tree(w.docs); fs=[p for p in sorted(good) if p.endswith((".txt",".csv",".docx",".jpg"))]; w.r.shuffle(fs)
    w.hit(fs[:45],"small"); cli("backup",w.db,"--plugged","--scan",quiet=True)
    cmp("SMALL restore everything, default choices",good,restore(w,"ID_REST_ALL","small%d-all"%seed,w.out)); restore(w,"ID_REST_CHANGED","small%d-chg"%seed,w.t/"R2")
def locked(seed):
    w=W("lock%d"%seed,seed=seed); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:60],"lock"); cli("backup",w.db,"--plugged","--scan",quiet=True); cli("backup",w.db,"--plugged","--accept-changes",quiet=True)
    got=restore(w,"ID_REST_ALL","lock%d-all"%seed,w.out); cmp("LOCKED first restore, default",good,got)
    for p in fs[:60]: w.w(p,got[p]); (w.docs/(p+".locked")).unlink()
    cmp("LOCKED put back and tidied",good,tree(w.docs))
    a=App(w.db,wait=8); cmd(a,"ID_M_SCAN"); time.sleep(4); a.shot("lock%d-after"%seed); says(a); a.close()
    t=restore(w,"ID_REST_CHANGED","lock%d-chg"%seed,w.t/"R2"); print("RESULT LOCKED Restore the changed files:",len(t),"files, leftovers of the attack:",sum(p.endswith(".locked") for p in t))
    t=restore(w,"ID_REST_ALL","lock%d-all2"%seed,w.t/"R3"); print("RESULT LOCKED Restore everything:",len(t),"files, leftovers:",sum(p.endswith(".locked") for p in t)); cmp("LOCKED everything again",good,{p:b for p,b in t.items() if p in good})
def alarm(seed):
    w=W("alarm%d"%seed,seed=seed); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:50],"full"); cli("backup",w.db,"--plugged","--scan",quiet=True)
    got=restore(w,"ID_REST_CHANGED","alarm%d-chg"%seed,w.out); cmp("ALARM restore the changed files",{p:good[p] for p in fs[:50]},got)
    for p in got: w.w(p,got[p])
    cmp("ALARM put back",good,tree(w.docs)); cli("backup",w.db,"--plugged","--scan")
    a=App(w.db,wait=9); a.shot("alarm%d-quiet"%seed); says(a); a.close()
    for p in fs[60:63]: w.w(p,contents(w.r,p.rsplit(".",1)[-1])); 
    a=App(w.db,wait=9); a.shot("alarm%d-3edits"%seed); says(a); a.win.post_message(0x111,125,0); walk(a,"alarm%d-next"%seed,w.t/"R9",most=2); a.close()
    cli("status",w.db); cli("backup",w.db,"--plugged")
def two():
    w=W("two",seed=7); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:2],"lock"); cli("backup",w.db,"--plugged","--scan",quiet=True); w.hit(fs[2:],"lock"); cli("backup",w.db,"--plugged","--scan")
    cmp("TWO restore everything, default",good,restore(w,"ID_REST_ALL","two-all",w.out))
def ordinary():
    w=W("ord",seed=5); w.blue.unplug()
    for i in range(6): w.w(f"d1/new{i}.txt",contents(w.r,"txt"))
    fs=sorted(tree(w.docs))
    for p in fs[:5]: w.w(p,contents(w.r,p.rsplit(".",1)[-1]))
    (w.docs/fs[9]).unlink(); (w.docs/"d2").rename(w.docs/"photos"); w.w("sub/\u00dcbung \u00e9.txt",b"accents")
    cli("backup",w.db,"--plugged","--scan",quiet=True); good=tree(w.docs); w.red.unplug(); w.blue.plug()
    a=App(w.db,wait=8); cmd(a,"ID_REST_ALL"); walk(a,"ord-blue",w.out); w.red.plug(); time.sleep(6); cmd(a,"ID_REST_CONTINUE"); walk(a,"ord-cont",w.out); says(a); a.close(); cmp("ORD two goes",good,strip(tree(w.out)))
    for p in sorted(good)[::5]: (w.docs/p).unlink()
    a=App(w.db,wait=8); cmd(a,"ID_REST_ALL"); walk(a,"ord-in",w.t,choose={"Restore into a backup root?":"Restore there anyway"}); a.shot("ord-in-done"); says(a); a.close(); cmp("ORD into the folders",good,tree(w.docs))
    if tree(w.docs)!=good: cli("restore",w.db,w.docs,"--deleted")
    shutil.move(str(w.t),"C:/q/lostpc"); w.t.mkdir(); cli("recover",w.blue.root,w.red.root,w.db)
    a=App(w.db,wait=8); walk(a,"new",w.docs,choose={"cannot be found":"Restore it from my backup drives"}); a.shot("new-done"); says(a); a.close(); cmp("NEWPC",good,tree(w.docs)); cli("status",w.db); cli("backup",w.db,"--plugged","--scan"); cmp("NEWPC after a backup",good,tree(w.docs))
C2={"may have been hit":"This PC is clean","Unplug the backup drives now":"This PC is clean"}
def every(way,seed):
    w=W(f"ev{way}{seed}",seed=seed); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:50],way); cli("backup",w.db,"--plugged","--scan",quiet=True)
    got=restore(w,"ID_REST_ALL",f"ev{way}{seed}",w.out,C2); cmp(f"EVERY {way}: Restore everything, default choices, refused attack",good,got); print("RESULT of the 70 not hit, there:",sum(p in got for p in fs[50:]))
def two2(seed):
    w=W("tw%d"%seed,seed=seed); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:2],"lock"); cli("backup",w.db,"--plugged","--scan",quiet=True); w.hit(fs[2:],"lock"); cli("backup",w.db,"--plugged","--scan",quiet=True)
    cmp("TWO restore everything, clean",good,restore(w,"ID_REST_ALL","tw%d"%seed,w.out,C2))

CLEAN.update(C2)
def few():
    w=W("few",n=200,seed=3); good=tree(w.docs); fs=[p for p in sorted(good) if p.endswith((".txt",".csv",".docx",".jpg"))]; w.r.shuffle(fs)
    w.hit(fs[:8],"small"); cli("backup",w.db,"--plugged","--scan",quiet=True)
    cmp("FEW restore everything, default choices",good,restore(w,"ID_REST_ALL","few-all",w.out))
def quiet():
    w=W("quiet",n=200,seed=4); fs=[p for p in sorted(tree(w.docs)) if p.endswith((".txt",".csv",".docx",".jpg"))]; w.r.shuffle(fs)
    for p in fs[:20]: w.w(p,contents(w.r,p.rsplit(".",1)[-1],3000))
    good=tree(w.docs); cli("backup",w.db,"--plugged","--scan",quiet=True)
    cmp("QUIET own edits, default choices",good,restore(w,"ID_REST_ALL","quiet-all",w.out))
for f,k in ((small,(1,)),(few,()),(quiet,())):
    try: print("\n=======",f.__name__,k); f(*k)
    except Exception: traceback.print_exc(file=sys.stdout)
