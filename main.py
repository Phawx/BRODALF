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
def walk(app,name,dest,quiet=10,most=14,answers=()):
    """Goes through every dialog with its default button; types dest in the folder picker."""
    last=time.time(); k=0; answers=list(answers)
    while time.time()-last<quiet and k<most and app.alive():
        ds=[d for d in app.dialogs() if d.class_name()=="#32770" or "BRODALF" in d.window_text()]
        if not ds: time.sleep(.5); continue
        d=ds[0]; time.sleep(.8); k+=1
        try:
            n=names(d); print(f"  -- dialog {name}-{k}: {d.window_text()!r}\n    {n[:4500]}"); app.shot(f"{name}-{k}")
            try: d.set_focus()
            except Exception: pass
            if "Choose this folder" in n or "Folder:" in n:
                e=[c for c in d.descendants(class_name="Edit") if c.is_visible()]
                e[-1].set_text(str(dest)); time.sleep(.3); app.button("Choose this folder",d)
            else: app.keys("{ENTER}")
        except Exception as ex: print("   step:",repr(ex)[:300]); app.keys("{ENTER}")
        time.sleep(1); last=time.time()
def cmd(app,i): app.win.post_message(0x111,ID[i],0)
def cmp(what,want,got):
    bad=[(p,"missing" if p not in got else "extra" if p not in want else "other") for p in sorted(set(want)|set(got)) if want.get(p)!=got.get(p)]
    print(f"RESULT {what}: {len(want)} expected, {len(got)} there, {len(bad)} differ {bad[:8]}")
def step(f):
    try: print("\n=======",f.__name__); f()
    except Exception: traceback.print_exc(file=sys.stdout)
def page(app,name):
    cmd2=ID["ID_M_TAB_FIRST"]
    app.shot(name); print(app.texts()[:5000])
def small():   # finding 1 in the window
    w=W("small",n=200,seed=3); good=tree(w.docs); fs=[p for p in sorted(good) if p.endswith((".txt",".csv",".docx",".jpg"))]; w.r.shuffle(fs)
    w.hit(fs[:45],"small"); cli("backup",w.db,"--plugged","--scan")
    a=App(w.db,wait=8); a.shot("small-window"); cmd(a,"ID_REST_ALL"); walk(a,"small-all",w.out); page(a,"small-after"); a.close(); cmp("small: restore everything, default choices",good,tree(w.out))
    a=App(w.db,wait=6); (w.t/"R2").mkdir(); cmd(a,"ID_REST_CHANGED"); walk(a,"small-chg",w.t/"R2"); a.close()
def attack():
    w=W("att"); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:50],"full")
    a=App(w.db,wait=8); cmd(a,"ID_M_SCAN"); walk(a,"att-scan",w.out); a.shot("att-scanned"); cmd(a,"ID_NEXT_BACKUP"); walk(a,"att-backup",w.out,most=3)
    a.shot("att-window"); cmd(a,"ID_REST_CHANGED"); walk(a,"att-chg",w.out); page(a,"att-after"); a.close(); cmp("attack refused: restore changed",{p:good[p] for p in fs[:50]},tree(w.out))
    cli("backup",w.db,"--plugged","--accept-changes")
    R=w.t/"R2"; R.mkdir(); a=App(w.db,wait=8); cmd(a,"ID_REST_ALL"); walk(a,"att-all",R); a.shot("att-all-after"); a.close(); cmp("attack accepted: restore everything",good,tree(R))
def locked():  # finding 2 in the window
    w=W("lock",seed=2); good=tree(w.docs); fs=sorted(good); w.r.shuffle(fs); w.hit(fs[:60],"lock"); cli("backup",w.db,"--plugged","--scan"); cli("backup",w.db,"--plugged","--accept-changes")
    a=App(w.db,wait=8); cmd(a,"ID_REST_ALL"); walk(a,"lock-all",w.docs); a.close(); print("PC has every good file:",all(tree(w.docs).get(p)==b for p,b in good.items()))
    for p in list(tree(w.docs)):
        if p.endswith(".locked"): (w.docs/p).unlink()
    cmp("after undoing and tidying",good,tree(w.docs))
    a=App(w.db,wait=8); cmd(a,"ID_M_SCAN"); walk(a,"lock-scan",w.out); a.shot("lock-scanned"); print(a.texts()[:2500])
    cmd(a,"ID_REST_CHANGED"); walk(a,"lock-chg",w.out); a.shot("lock-chg-after"); a.close(); t=tree(w.out); print("RESULT locked: Restore the changed files brings",len(t),"files, encrypted leftovers:",sum(p.endswith(".locked") for p in t))
    R=w.t/"R2"; R.mkdir(); a=App(w.db,wait=8); cmd(a,"ID_REST_ALL"); walk(a,"lock-all2",R); a.close(); cmp("locked: restore everything, default",good,tree(R))
def ordinary():
    w=W("ord",seed=5); w.blue.unplug(); 
    for i in range(6): w.w(f"d1/new{i}.txt",contents(w.r,"txt"))
    fs=sorted(tree(w.docs)); 
    for p in fs[:5]: w.w(p,contents(w.r,p.rsplit(".",1)[-1]))
    (w.docs/fs[9]).unlink(); (w.docs/"d2").rename(w.docs/"photos"); w.w("sub/\u00dcbung \u00e9.txt",b"accents"); (w.docs/"ro.txt").write_bytes(b"read only"); os.chmod(w.docs/"ro.txt",0o444)
    cli("backup",w.db,"--plugged","--scan"); good=tree(w.docs); w.red.unplug(); w.blue.plug()
    a=App(w.db,wait=8); cmd(a,"ID_REST_ALL"); walk(a,"ord-blue",w.out); page(a,"ord-half"); w.red.plug(); time.sleep(6); walk(a,"ord-red",w.out,quiet=5); a.shot("ord-plugged"); cmd(a,"ID_REST_CONTINUE"); walk(a,"ord-cont",w.out); page(a,"ord-done"); a.close(); cmp("ordinary: two goes",good,tree(w.out))
    # into the folders themselves
    gone=sorted(good)[::3]
    for p in gone: os.chmod(w.docs/p,0o666); (w.docs/p).unlink()
    a=App(w.db,wait=8); a.shot("ord-inplace-before"); cmd(a,"ID_REST_ALL"); walk(a,"ord-in",w.docs); a.shot("ord-inplace"); a.close(); cmp("ordinary: into the folders",good,tree(w.docs))
    # a new PC
    shutil.move(str(w.t),"C:/q/lostpc"); w.t.mkdir(); a=App(None,wait=6); a.shot("new-start"); print(a.texts()[:2500]); print(a.menus()[:3000])
    c,o=cli("recover",w.red.root,w.db); a.close(); a=App(w.db,wait=8); walk(a,"new-open",w.docs,quiet=5,most=4); a.shot("new-opened"); w.docs.mkdir(exist_ok=True); cmd(a,"ID_REST_ALL"); walk(a,"new-all",w.docs); page(a,"new-after"); a.close(); cmp("new PC",good,tree(w.docs)); cli("status",w.db); cli("backup",w.db,"--plugged","--scan"); cmp("new PC, after a backup",good,tree(w.docs))
for f in (small,locked,attack,ordinary): step(f)
